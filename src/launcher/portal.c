/*
 * portal.c - the desktop's file and folder chooser, through xdg-desktop-portal.
 *
 * The call (org.freedesktop.portal.FileChooser.OpenFile) returns a request
 * handle at once. The answer comes later as a Response signal on that handle,
 * carrying the chosen files as file:// URIs. We wait for that signal on the
 * session bus. The user's dialog is modal, so the wait blocks like the other
 * native dialogs.
 */
#include "portal.h"

#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PORTAL_DEST "org.freedesktop.portal.Desktop"
#define PORTAL_PATH "/org/freedesktop/portal/desktop"
#define PORTAL_FILECHOOSER "org.freedesktop.portal.FileChooser"
#define PORTAL_REQUEST "org.freedesktop.portal.Request"

static void set_err(char *err, size_t errn, const char *msg) {
    if (err && errn) snprintf(err, errn, "%s", msg);
}

/* Adds {key: <variant string>} to an a{sv} array. */
static void add_string_option(DBusMessageIter *arr, const char *key, const char *value) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &value);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(arr, &entry);
}

/* Adds {key: <variant bool>} to an a{sv} array. */
static void add_bool_option(DBusMessageIter *arr, const char *key, dbus_bool_t value) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &value);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(arr, &entry);
}

/* Adds "filters": one filter named `name` with one glob pattern, e.g. "*.cue". */
static void add_filter_option(DBusMessageIter *arr, const char *name, const char *pattern) {
    DBusMessageIter entry, var, filters, filter, patterns, pat;
    dbus_uint32_t glob = 0;   /* 0: a glob pattern (1 would be a MIME type) */
    dbus_message_iter_open_container(arr, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    const char *key = "filters";
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "a(sa(us))", &var);
    dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "(sa(us))", &filters);
    dbus_message_iter_open_container(&filters, DBUS_TYPE_STRUCT, NULL, &filter);
    dbus_message_iter_append_basic(&filter, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&filter, DBUS_TYPE_ARRAY, "(us)", &patterns);
    dbus_message_iter_open_container(&patterns, DBUS_TYPE_STRUCT, NULL, &pat);
    dbus_message_iter_append_basic(&pat, DBUS_TYPE_UINT32, &glob);
    dbus_message_iter_append_basic(&pat, DBUS_TYPE_STRING, &pattern);
    dbus_message_iter_close_container(&patterns, &pat);
    dbus_message_iter_close_container(&filter, &patterns);
    dbus_message_iter_close_container(&filters, &filter);
    dbus_message_iter_close_container(&var, &filters);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(arr, &entry);
}

/* Undoes the percent-encoding of a file:// URI's path, in place. */
static void unescape_uri(char *s) {
    char *out = s;
    for (char *in = s; *in; in++) {
        if (in[0] == '%' && in[1] && in[2]) {
            char hex[3] = { in[1], in[2], 0 };
            *out++ = (char)strtol(hex, NULL, 16);
            in += 2;
        } else {
            *out++ = *in;
        }
    }
    *out = 0;
}

/* Takes the first file:// URI of a Response's results ("uris", as) into out as a local path. */
static int first_uri_path(DBusMessageIter *dict, char *out, size_t cap) {
    int found = 0;
    while (dbus_message_iter_get_arg_type(dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, var, uris;
        dbus_message_iter_recurse(dict, &entry);
        const char *key = NULL;
        dbus_message_iter_get_basic(&entry, &key);
        dbus_message_iter_next(&entry);
        if (key && strcmp(key, "uris") == 0 && dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&entry, &var);
            if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&var, &uris);
                if (dbus_message_iter_get_arg_type(&uris) == DBUS_TYPE_STRING) {
                    const char *uri = NULL;
                    dbus_message_iter_get_basic(&uris, &uri);
                    if (uri && strncmp(uri, "file://", 7) == 0) {
                        snprintf(out, cap, "%s", uri + 7);
                        unescape_uri(out);
                        found = 1;
                    }
                }
            }
        }
        dbus_message_iter_next(dict);
    }
    return found;
}

int portal_color_scheme(void) {
    static DBusConnection *bus;
    DBusError derr;
    dbus_error_init(&derr);
    if (!bus) {
        bus = dbus_bus_get(DBUS_BUS_SESSION, &derr);
        if (!bus) {
            dbus_error_free(&derr);
            return -1;
        }
        dbus_connection_set_exit_on_disconnect(bus, FALSE);
    }

    /* Settings.Read(namespace, key) -> v; the value is a variant inside that variant. */
    DBusMessage *call = dbus_message_new_method_call(PORTAL_DEST, PORTAL_PATH, "org.freedesktop.portal.Settings", "Read");
    if (!call) return -1;
    const char *ns = "org.freedesktop.appearance";
    const char *key = "color-scheme";
    dbus_message_append_args(call, DBUS_TYPE_STRING, &ns, DBUS_TYPE_STRING, &key, DBUS_TYPE_INVALID);
    DBusMessage *reply = dbus_connection_send_with_reply_and_block(bus, call, 2000, &derr);
    dbus_message_unref(call);
    if (!reply) {
        dbus_error_free(&derr);
        return -1;
    }

    int scheme = -1;   /* 0 no preference, 1 dark, 2 light */
    DBusMessageIter it;
    if (dbus_message_iter_init(reply, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
        DBusMessageIter inner = it;
        while (dbus_message_iter_get_arg_type(&inner) == DBUS_TYPE_VARIANT) {
            DBusMessageIter next;
            dbus_message_iter_recurse(&inner, &next);
            inner = next;
        }
        if (dbus_message_iter_get_arg_type(&inner) == DBUS_TYPE_UINT32) {
            dbus_uint32_t v = 0;
            dbus_message_iter_get_basic(&inner, &v);
            if (v == 1) scheme = 1;
            else if (v == 2) scheme = 0;
        }
    }
    dbus_message_unref(reply);
    return scheme;
}

int portal_choose(portal_kind kind, const char *title, const char *filter_name, const char *filter_ext,
                  char *out, size_t cap, char *err, size_t errn) {
    static DBusConnection *bus;
    static unsigned counter;
    DBusError derr;
    dbus_error_init(&derr);

    if (!bus) {
        bus = dbus_bus_get(DBUS_BUS_SESSION, &derr);
        if (!bus) {
            set_err(err, errn, derr.message ? derr.message : "no session bus");
            dbus_error_free(&derr);
            return -1;
        }
        dbus_connection_set_exit_on_disconnect(bus, FALSE);
    }

    /* OpenFile(parent_window, title, options) */
    DBusMessage *call = dbus_message_new_method_call(PORTAL_DEST, PORTAL_PATH, PORTAL_FILECHOOSER, "OpenFile");
    if (!call) {
        set_err(err, errn, "out of memory");
        return -1;
    }
    char token[64];
    snprintf(token, sizeof token, "thotd%u", ++counter);
    const char *parent = "";
    const char *ttl = title ? title : "Choose";
    DBusMessageIter args, opts;
    dbus_message_iter_init_append(call, &args);
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &parent);
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &ttl);
    dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &opts);
    add_string_option(&opts, "handle_token", token);
    if (kind == PORTAL_OPEN_FOLDER) {
        add_bool_option(&opts, "directory", TRUE);
    } else if (filter_ext && *filter_ext) {
        char pattern[128];
        snprintf(pattern, sizeof pattern, "*.%s", filter_ext);
        add_filter_option(&opts, filter_name ? filter_name : filter_ext, pattern);
    }
    add_bool_option(&opts, "multiple", FALSE);
    dbus_message_iter_close_container(&args, &opts);

    DBusMessage *reply = dbus_connection_send_with_reply_and_block(bus, call, -1, &derr);
    dbus_message_unref(call);
    if (!reply) {
        set_err(err, errn, derr.message ? derr.message : "the file chooser portal did not answer");
        dbus_error_free(&derr);
        return -1;
    }
    /* The reply names the request object that will carry the answer. */
    const char *handle = NULL;
    if (!dbus_message_get_args(reply, &derr, DBUS_TYPE_OBJECT_PATH, &handle, DBUS_TYPE_INVALID) || !handle) {
        set_err(err, errn, derr.message ? derr.message : "unexpected reply from the file chooser portal");
        dbus_error_free(&derr);
        dbus_message_unref(reply);
        return -1;
    }
    char handle_copy[512];
    snprintf(handle_copy, sizeof handle_copy, "%s", handle);
    dbus_message_unref(reply);

    char rule[700];
    snprintf(rule, sizeof rule,
             "type='signal',interface='" PORTAL_REQUEST "',member='Response',path='%s'", handle_copy);
    dbus_bus_add_match(bus, rule, &derr);
    if (dbus_error_is_set(&derr)) {
        set_err(err, errn, derr.message);
        dbus_error_free(&derr);
        return -1;
    }

    /* Wait for the user's answer. */
    for (;;) {
        if (!dbus_connection_read_write(bus, -1)) {
            set_err(err, errn, "the session bus closed");
            return -1;
        }
        DBusMessage *m;
        while ((m = dbus_connection_pop_message(bus)) != NULL) {
            if (dbus_message_is_signal(m, PORTAL_REQUEST, "Response") &&
                strcmp(dbus_message_get_path(m), handle_copy) == 0) {
                DBusMessageIter it, dict;
                dbus_uint32_t code = 2;
                int result = -1;
                dbus_message_iter_init(m, &it);
                if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_UINT32) dbus_message_iter_get_basic(&it, &code);
                dbus_message_iter_next(&it);
                if (code == 0) {
                    dbus_message_iter_recurse(&it, &dict);
                    result = first_uri_path(&dict, out, cap) ? 1 : -1;
                    if (result < 0) set_err(err, errn, "the chooser returned no path");
                } else if (code == 1) {
                    result = 0;   /* cancelled */
                } else {
                    set_err(err, errn, "the file chooser portal failed");
                }
                dbus_message_unref(m);
                return result;
            }
            dbus_message_unref(m);
        }
    }
}
