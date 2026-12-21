// SPDX-License-Identifier: AGPL-3.0-only
// Part of a static build of lpac (https://github.com/estkme-group/lpac), whose
// driver code is AGPL-3.0-only; this file is distributed under the same license.
// Replacement for lpac's euicc-driver-loader.c: drivers are compiled in, not dlopen'ed.
// Needed because the modem's old glibc can't run this toolchain's dynamic binaries,
// and a static (musl) build has no dlopen.
#include "driver.h"
#include <cjson/cJSON.h>
#include <euicc/interface.h>
#include <lpac/utils.h>
#include <stdio.h>
#include <string.h>

extern const struct euicc_driver driver_apdu_at_if;
extern const struct euicc_driver driver_http_curlcli_if;
static const struct euicc_driver *builtin[] = {&driver_apdu_at_if, &driver_http_curlcli_if, NULL};

static const struct euicc_driver *_driver_apdu, *_driver_http;
struct euicc_apdu_interface euicc_driver_interface_apdu;
struct euicc_http_interface euicc_driver_interface_http;

static const struct euicc_driver *find(enum euicc_driver_type t, const char *name) {
    for (int i = 0; builtin[i]; i++)
        if (builtin[i]->type == t && (name == NULL || !strcmp(name, builtin[i]->name)))
            return builtin[i];
    return NULL;
}

int euicc_driver_list(int argc, char **argv) {
    cJSON *p = cJSON_CreateObject(), *a = cJSON_CreateArray(), *h = cJSON_CreateArray();
    for (int i = 0; builtin[i]; i++)
        cJSON_AddItemToArray(builtin[i]->type == DRIVER_APDU ? a : h, cJSON_CreateString(builtin[i]->name));
    cJSON_AddItemToObject(p, ENV_APDU_DRIVER, a);
    cJSON_AddItemToObject(p, ENV_HTTP_DRIVER, h);
    json_print("driver", p);
    return 0;
}

int euicc_driver_init(const char *apdu_name, const char *http_name) {
    if (!(_driver_apdu = find(DRIVER_APDU, apdu_name))) { fprintf(stderr, "No APDU driver found\n"); return -1; }
    if (!(_driver_http = find(DRIVER_HTTP, http_name))) { fprintf(stderr, "No HTTP driver found\n"); return -1; }
    if (_driver_apdu->init(&euicc_driver_interface_apdu)) { fprintf(stderr, "APDU driver init failed\n"); return -1; }
    if (_driver_http->init(&euicc_driver_interface_http)) { fprintf(stderr, "HTTP driver init failed\n"); return -1; }
    return 0;
}

void euicc_driver_fini(void) {
    if (_driver_apdu && _driver_apdu->fini) _driver_apdu->fini(&euicc_driver_interface_apdu);
    if (_driver_http && _driver_http->fini) _driver_http->fini(&euicc_driver_interface_http);
}

int euicc_driver_main_apdu(int argc, char **argv) {
    if (!_driver_apdu || !_driver_apdu->main) return -1;
    return _driver_apdu->main(&euicc_driver_interface_apdu, argc, argv);
}

int euicc_driver_main_http(int argc, char **argv) {
    if (!_driver_http || !_driver_http->main) return -1;
    return _driver_http->main(&euicc_driver_interface_http, argc, argv);
}
