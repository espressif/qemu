/*
 * QTest verifying that concrete devices survive QMP device-list-properties
 * without crashing or mutating the QOM tree on -machine none and on every
 * ESP machine.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qapi/qmp/qdict.h"
#include "qapi/qmp/qlist.h"
#include "esp-qtest.h"

static void introspect_all_devices(const char *args, int passes)
{
    QTestState *qts = qtest_init(args);
    g_autofree char *qom_before = qtest_hmp(qts, "info qom-tree");
    g_autofree char *qom_after = NULL;
    QDict *resp;
    QList *types;
    QListEntry *entry;

    resp = qtest_qmp(qts, "{'execute': 'qom-list-types',"
                          " 'arguments': {'implements': 'device',"
                          "               'abstract': false}}");
    g_assert(qdict_haskey(resp, "return"));
    types = qdict_get_qlist(resp, "return");

    for (int pass = 0; pass < passes; pass++) {
        QLIST_FOREACH_ENTRY(types, entry) {
            QDict *item = qobject_to(QDict, qlist_entry_obj(entry));
            const char *type = qdict_get_try_str(item, "name");
            QDict *prop_resp;

            g_assert_nonnull(type);
            prop_resp = qtest_qmp(qts, "{'execute': 'device-list-properties',"
                                       " 'arguments': {'typename': %s}}",
                                  type);
            g_assert(qdict_haskey(prop_resp, "return"));
            qobject_unref(prop_resp);
        }
    }

    qom_after = qtest_hmp(qts, "info qom-tree");
    g_assert_cmpstr(qom_before, ==, qom_after);

    qobject_unref(resp);
    qtest_quit(qts);
}

static void test_introspect_none(void)
{
    introspect_all_devices("-nodefaults -machine none", 2);
}

static void test_introspect_machine(const void *data)
{
    const char *machine = data;
    g_autofree char *args = g_strdup_printf("-machine %s", machine);

    introspect_all_devices(args, 1);
}

static void add_esp_introspect_test(const char *mname)
{
    g_autofree char *path =
        g_strdup_printf("/esp/introspect/%s/device-list-properties", mname);
    qtest_add_data_func_full(path, g_strdup(mname),
                             test_introspect_machine, g_free);
}

static void register_introspect_tests(void)
{
    qtest_add_func("/esp/introspect/none/device-list-properties",
                   test_introspect_none);
    esp_qtest_for_every_machine(add_esp_introspect_test);
}

ESP_QTEST_SUITE(register_introspect_tests)
