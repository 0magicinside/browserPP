#include <lib/flipper_application/flipper_application.h>
#include <lib/subghz/protocols/base.h>
#include <protocols/protopirate_protocol_plugins.h>
#include <stdlib.h>
#include <string.h>

#include <protocols/chrysler_v0.h>
#include <protocols/fiat_v0.h>
#include <protocols/fiat_v1.h>
#include <protocols/fiat_v2.h>
#include <protocols/ford_v0.h>
#include <protocols/ford_v1.h>
#include <protocols/ford_v2.h>
#include <protocols/ford_v3.h>
#include <protocols/honda_static.h>
#include <protocols/honda_v1.h>
#include <protocols/honda_v2.h>
#include <protocols/kia_v0.h>
#include <protocols/kia_v1.h>
#include <protocols/kia_v2.h>
#include <protocols/kia_v3_v4.h>
#include <protocols/kia_v5.h>
#include <protocols/kia_v6.h>
#include <protocols/kia_v7.h>
#include <protocols/mazda_v0.h>
#include <protocols/psa.h>
#include <protocols/renault_v0.h>
#include <protocols/renault_v1.h>
#include <protocols/scher_khan.h>
#include <protocols/star_line.h>
#include <protocols/subaru.h>
#include <protocols/vag.h>
#include <protocols/protocols_common.h>

#include "../../defines.h"

extern const FlipperAppPluginDescriptor* protopirate_about_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_bruteforce_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_config_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_emulate_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_remote_analyzer_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_saved_info_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_sub_decode_plugin_ep(void);
#ifdef ENABLE_TIMING_TUNER_SCENE
extern const FlipperAppPluginDescriptor* protopirate_timing_tuner_plugin_ep(void);
#endif
#ifdef ENABLE_WELCOME_SCREEN
extern const FlipperAppPluginDescriptor* protopirate_welcome_plugin_ep(void);
#endif

extern const FlipperAppPluginDescriptor* protopirate_am_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_am_vag_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_fm_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_fm_f4_plugin_ep(void);
extern const FlipperAppPluginDescriptor* protopirate_fm_honda1_plugin_ep(void);

static const ElfApiInterface g_dummy_fw_api = {
    .api_version_major = 0,
    .api_version_minor = 0,
    .resolver_callback = NULL,
};
const ElfApiInterface* const firmware_api_interface = &g_dummy_fw_api;

/* Helper macro creating a single-protocol TX plugin descriptor backed by compiled protocol */
#define DEFINE_TX_PLUGIN(SHORT_NAME, PROTO_SYM)                                             \
    static const SubGhzProtocol* const tx_items_##SHORT_NAME[] = {&(PROTO_SYM)};            \
    static const SubGhzProtocolRegistry tx_reg_##SHORT_NAME = {                             \
        .items = tx_items_##SHORT_NAME,                                                     \
        .size = 1,                                                                          \
    };                                                                                      \
    static const ProtoPirateProtocolPlugin tx_plug_##SHORT_NAME = {                         \
        .registry = &tx_reg_##SHORT_NAME,                                                   \
        .release = pp_shared_upload_release,                                                \
    };                                                                                      \
    static const FlipperAppPluginDescriptor tx_desc_##SHORT_NAME = {                        \
        .appid = PROTOPIRATE_PROTOCOL_PLUGIN_APP_ID,                                        \
        .ep_api_version = PROTOPIRATE_PROTOCOL_PLUGIN_API_VERSION,                          \
        .entry_point = &tx_plug_##SHORT_NAME,                                               \
    };

DEFINE_TX_PLUGIN(chrysler_v0, chrysler_protocol_v0)
DEFINE_TX_PLUGIN(fiat_v0, fiat_protocol_v0)
DEFINE_TX_PLUGIN(fiat_v1, fiat_v1_protocol)
DEFINE_TX_PLUGIN(fiat_v2, fiat_v2_protocol)
DEFINE_TX_PLUGIN(ford_v0, ford_protocol_v0)
DEFINE_TX_PLUGIN(ford_v1, ford_protocol_v1)
DEFINE_TX_PLUGIN(ford_v2, ford_protocol_v2)
DEFINE_TX_PLUGIN(ford_v3, ford_protocol_v3)
DEFINE_TX_PLUGIN(honda_static, honda_static_protocol)
DEFINE_TX_PLUGIN(honda_v1, honda_v1_protocol)
DEFINE_TX_PLUGIN(honda_v2, honda_v2_protocol)
DEFINE_TX_PLUGIN(kia_v0, kia_protocol_v0)
DEFINE_TX_PLUGIN(kia_v1, kia_protocol_v1)
DEFINE_TX_PLUGIN(kia_v2, kia_protocol_v2)
DEFINE_TX_PLUGIN(kia_v3_v4, kia_protocol_v3_v4)
DEFINE_TX_PLUGIN(kia_v5, kia_protocol_v5)
DEFINE_TX_PLUGIN(kia_v6, kia_protocol_v6)
DEFINE_TX_PLUGIN(kia_v7, kia_protocol_v7)
DEFINE_TX_PLUGIN(mazda_v0, mazda_v0_protocol)
DEFINE_TX_PLUGIN(psa, psa_protocol)
DEFINE_TX_PLUGIN(renault_v0, renault_v0_protocol)
DEFINE_TX_PLUGIN(renault_v1, renault_v1_protocol)
DEFINE_TX_PLUGIN(scher_khan, subghz_protocol_scher_khan)
DEFINE_TX_PLUGIN(star_line, subghz_protocol_star_line)
DEFINE_TX_PLUGIN(subaru, subaru_protocol)
DEFINE_TX_PLUGIN(vag, vag_protocol)

typedef const FlipperAppPluginDescriptor* (*EpGetter)(void);

typedef struct {
    const char* suffix;
    const FlipperAppPluginDescriptor* static_desc;
    EpGetter getter;
} BuiltinPluginEntry;

static const BuiltinPluginEntry g_plugins[] = {
    {"pp_about.fal", NULL, protopirate_about_plugin_ep},
    {"pp_bf.fal", NULL, protopirate_bruteforce_plugin_ep},
    {"pp_config.fal", NULL, protopirate_config_plugin_ep},
    {"pp_emulate.fal", NULL, protopirate_emulate_plugin_ep},
    {"pp_ra.fal", NULL, protopirate_remote_analyzer_plugin_ep},
    {"pp_saved.fal", NULL, protopirate_saved_info_plugin_ep},
    {"pp_sd.fal", NULL, protopirate_sub_decode_plugin_ep},
#ifdef ENABLE_TIMING_TUNER_SCENE
    {"pp_tt.fal", NULL, protopirate_timing_tuner_plugin_ep},
#endif
#ifdef ENABLE_WELCOME_SCREEN
    {"pp_welcome.fal", NULL, protopirate_welcome_plugin_ep},
#endif

    {"am_def.fal", NULL, protopirate_am_plugin_ep},
    {"am_vag.fal", NULL, protopirate_am_vag_plugin_ep},
    {"fm_def.fal", NULL, protopirate_fm_plugin_ep},
    {"fm_f4.fal", NULL, protopirate_fm_f4_plugin_ep},
    {"fm_honda1.fal", NULL, protopirate_fm_honda1_plugin_ep},

    {"tx_chrysler_v0.fal", &tx_desc_chrysler_v0, NULL},
    {"tx_fiat_v0.fal", &tx_desc_fiat_v0, NULL},
    {"tx_fiat_v1.fal", &tx_desc_fiat_v1, NULL},
    {"tx_fiat_v2.fal", &tx_desc_fiat_v2, NULL},
    {"tx_ford_v0.fal", &tx_desc_ford_v0, NULL},
    {"tx_ford_v1.fal", &tx_desc_ford_v1, NULL},
    {"tx_ford_v2.fal", &tx_desc_ford_v2, NULL},
    {"tx_ford_v3.fal", &tx_desc_ford_v3, NULL},
    {"tx_honda_static.fal", &tx_desc_honda_static, NULL},
    {"tx_honda_v1.fal", &tx_desc_honda_v1, NULL},
    {"tx_honda_v2.fal", &tx_desc_honda_v2, NULL},
    {"tx_kia_v0.fal", &tx_desc_kia_v0, NULL},
    {"tx_kia_v1.fal", &tx_desc_kia_v1, NULL},
    {"tx_kia_v2.fal", &tx_desc_kia_v2, NULL},
    {"tx_kia_v3_v4.fal", &tx_desc_kia_v3_v4, NULL},
    {"tx_kia_v5.fal", &tx_desc_kia_v5, NULL},
    {"tx_kia_v6.fal", &tx_desc_kia_v6, NULL},
    {"tx_kia_v7.fal", &tx_desc_kia_v7, NULL},
    {"tx_mazda_v0.fal", &tx_desc_mazda_v0, NULL},
    {"tx_psa.fal", &tx_desc_psa, NULL},
    {"tx_renault_v0.fal", &tx_desc_renault_v0, NULL},
    {"tx_renault_v1.fal", &tx_desc_renault_v1, NULL},
    {"tx_scher_khan.fal", &tx_desc_scher_khan, NULL},
    {"tx_star_line.fal", &tx_desc_star_line, NULL},
    {"tx_subaru.fal", &tx_desc_subaru, NULL},
    {"tx_vag.fal", &tx_desc_vag, NULL},
};

struct FlipperApplication {
    const FlipperAppPluginDescriptor* desc;
};

static const char* path_basename(const char* path) {
    if(!path) return "";
    const char* s = strrchr(path, '/');
    return s ? (s + 1) : path;
}

FlipperApplication* flipper_application_alloc(
    Storage* storage,
    const ElfApiInterface* api_interface) {
    (void)storage;
    (void)api_interface;
    return (FlipperApplication*)calloc(1, sizeof(FlipperApplication));
}

void flipper_application_free(FlipperApplication* app) {
    free(app);
}

FlipperApplicationPreloadStatus flipper_application_preload(
    FlipperApplication* app,
    const char* path) {
    if(!app || !path) return FlipperApplicationPreloadStatusInvalidFile;
    const char* base = path_basename(path);
    for(size_t i = 0; i < sizeof(g_plugins) / sizeof(g_plugins[0]); i++) {
        if(strcmp(base, g_plugins[i].suffix) == 0) {
            app->desc = g_plugins[i].getter ? g_plugins[i].getter() : g_plugins[i].static_desc;
            return FlipperApplicationPreloadStatusSuccess;
        }
    }
    return FlipperApplicationPreloadStatusInvalidFile;
}

FlipperApplicationLoadStatus flipper_application_map_to_memory(FlipperApplication* app) {
    return (app && app->desc) ? FlipperApplicationLoadStatusSuccess :
                                FlipperApplicationLoadStatusUnspecifiedError;
}

bool flipper_application_is_plugin(const FlipperApplication* app) {
    return app && app->desc != NULL;
}

const FlipperAppPluginDescriptor* flipper_application_plugin_get_descriptor(
    const FlipperApplication* app) {
    return app ? app->desc : NULL;
}
