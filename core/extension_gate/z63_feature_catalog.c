#include "z63_feature_catalog.h"

static const z63_extension_desc_t k_catalog[Z63_FEATURE_CATALOG_COUNT] = {
    {
        Z63_FEATURE_BATTERY_GUARD, "battery_guard", 0,
        "setup.status.battery_guard", Z63_EXT_KIND_STATUS,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_SETUP, 690u, 110, 0x4901u, 0x4a01u, 0x4b01u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_CFGMENU, "cfgmenu", "card.files",
        "setup.status.z63_config", Z63_EXT_KIND_DIAGNOSTIC,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_SETUP, 690u, 120, 0x4902u, 0x4a02u, 0x4b02u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_COMPOSE, "compose", "camera.display.scene",
        "shooting.display.composition_guide", Z63_EXT_KIND_OVERLAY,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_DISPLAY, 0u, 20, 0x4903u, 0x4a03u, 0x4b03u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_FALSE_COLOR, "false_color", "camera.video.preview_frame",
        "shooting.display.false_color", Z63_EXT_KIND_OVERLAY,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_DISPLAY, 0u, 30, 0x4904u, 0x4a04u, 0x4b04u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_GYRO_GCSV, "gyro_gcsv", "camera.motion.gyro",
        "shooting.display.gyro_gcsv", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_SHOOTING, 0u, 40, 0x4905u, 0x4a05u, 0x4b05u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_H265_QUALITY, "h265_quality", "camera.video.quality",
        "video.record.quality.h265", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_VIDEO, 0u, 10, 0x4906u, 0x4a06u, 0x4b06u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_AI_MODEL_SWITCH, "ai_model_switch", "camera.ai.model",
        "af.subject_detection.model", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_AF, 0u, 10, 0x4907u, 0x4a07u, 0x4b07u,
        Z63_CATEGORY_FOCUS
    },
    {
        Z63_FEATURE_NRAW_TIER, "nraw_tier", "camera.video.codec_nraw",
        "video.record.quality.nraw", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_VIDEO, 0u, 20, 0x4908u, 0x4a08u, 0x4b08u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_PAIRED_HDR, "paired_hdr", "camera.video.paired_exposure",
        "photo.shoot.exposure.paired_hdr", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_PHOTO, 0u, 30, 0x4909u, 0x4a09u, 0x4b09u,
        Z63_CATEGORY_PHOTO
    },
    {
        Z63_FEATURE_PHOTO_PRESETS, "photo_presets", "camera.photo.color",
        "photo.shoot.color.presets", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_PHOTO, 0u, 20, 0x490au, 0x4a0au, 0x4b0au,
        Z63_CATEGORY_PHOTO
    },
    {
        Z63_FEATURE_PRO_RES_CTRL, "prores_ctrl", "camera.video.controls",
        "video.record.quality.prores", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_VIDEO, 0u, 30, 0x490bu, 0x4a0bu, 0x4b0bu,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_R3D_NE, "r3d_ne", "camera.video.r3d_ne",
        "video.record.quality.r3d_ne", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_VIDEO, 0u, 50, 0x490cu, 0x4a0cu, 0x4b0cu,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_RAW_QUALITY, "raw_quality", "camera.photo.raw_quality",
        "photo.shoot.quality.raw", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_PHOTO, 0u, 10, 0x490du, 0x4a0du, 0x4b0du,
        Z63_CATEGORY_PHOTO
    },
    {
        Z63_FEATURE_VIDEO_COLOR_LUT, "video_color_lut", "camera.video.color",
        "video.record.color.log_lut", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_VIDEO, 0u, 40, 0x490eu, 0x4a0eu, 0x4b0eu,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_ZH_FONT, "zh_font", "z63.c201.assets",
        "system.font.zh_cn_misans", Z63_EXT_KIND_FONT,
        Z63_EXT_FLAG_DEFAULT_ON,
        Z63_MENU_AREA_NONE, 0u, 0, 0u, 0u, 0u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_RAW_PRECAPTURE, "raw_precapture", "camera.photo.raw_precapture",
        "photo.shoot.release_c15_c30.quality.raw_he", Z63_EXT_KIND_PROVIDER,
        0u,
        Z63_MENU_AREA_NONE, 0u, 0, 0u, 0u, 0u,
        Z63_CATEGORY_PHOTO
    },
    {
        Z63_FEATURE_WAV_SHUTTER, "wav_shutter", "camera.photo.wav_shutter",
        "shooting.custom.camera_sounds.shutter_sound", Z63_EXT_KIND_PROVIDER,
        0u,
        Z63_MENU_AREA_NONE, 0u, 0, 0u, 0u, 0u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_NLOG_NR, "item51.nlog_nr", "camera.video.noise",
        "video.record.high_iso_nr", Z63_EXT_KIND_PROVIDER,
        0u,
        Z63_MENU_AREA_VIDEO, 0x10au, 100, 0x3006u, 876u, 0u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_LOG_TYPE, "item51.log_type", "camera.video.log_type",
        "video.record.log_type", Z63_EXT_KIND_PROVIDER,
        0u,
        Z63_MENU_AREA_VIDEO, 0x10au, 110, 0x7f44u, 0u, 0u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_VIEW_ASSIST, "item51.view_assist", "camera.video.view_assist",
        "monitor.view_assist", Z63_EXT_KIND_PROVIDER,
        0u,
        Z63_MENU_AREA_DISPLAY, 0x193u, 120, 0x33d1u, 1512u, 0u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_DESQUEEZE, "desqueeze", "camera.video.desqueeze",
        "video.record.display.desqueeze", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_VIDEO, 0u, 55, 0x490fu, 0x4a0fu, 0x4b0fu,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_DEBUG_BRIDGE, "debug_bridge", "z63.debug.bridge",
        "system.debug.bridge", Z63_EXT_KIND_DIAGNOSTIC,
        0u,
        Z63_MENU_AREA_SETUP, 0u, 130, 0u, 0u, 0u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_AF_SUBJECT_OVERLAY, "af_subject_overlay", "camera.af.subject_overlay",
        "af.subject_detection.single_point_overlay", Z63_EXT_KIND_OVERLAY,
        Z63_EXT_FLAG_UI_ROW | Z63_EXT_FLAG_HIDDEN,
        Z63_MENU_AREA_AF, 0x92u, 30, 0x7f88u, 0x4c10u, 0x4b10u,
        Z63_CATEGORY_FOCUS
    },
    {
        Z63_FEATURE_PIXEL_SHIFT, "pixel_shift_merge", "camera.photo.pixel_shift",
        "photo.retouch.pixel_shift_merge", Z63_EXT_KIND_PROVIDER,
        0u,                                /* real backend: psmerge_builtin.c */
        Z63_MENU_AREA_PHOTO, 0u, 40, 0x4910u, 0x4a10u, 0x4b10u,
        Z63_CATEGORY_PHOTO
    },
    {
        Z63_FEATURE_PHOTO_TOOLS, "photo_tools", "camera.photo.tools",
        "photo.shoot.tone.image_area", Z63_EXT_KIND_PROVIDER,
        0u,
        Z63_MENU_AREA_NONE, 0u, 0, 0u, 0u, 0u,
        Z63_CATEGORY_PHOTO
    },
    {
        Z63_FEATURE_THEME, "theme", "camera.display.theme",
        "setup.display.theme", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_SETUP, 690u, 140, 0x4911u, 0x4a11u, 0x4b11u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_CARD_CLEANUP, "card_cleanup", "camera.card.cleanup",
        "setup.card.cleanup", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_SETUP, 690u, 135, 0x4912u, 0x4a12u, 0x4b12u,
        Z63_CATEGORY_SYSTEM
    },
    {
        Z63_FEATURE_VIDEO_ORIENT, "video_orient", "camera.video.orientation",
        "video.record.orientation", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_VIDEO, 0u, 60, 0x4913u, 0x4a13u, 0x4b13u,
        Z63_CATEGORY_VIDEO
    },
    {
        Z63_FEATURE_HANDHELD_GUIDE, "handheld_guide", "camera.shooting.handheld_guide",
        "setup.shooting.handheld_guide", Z63_EXT_KIND_PROVIDER,
        Z63_EXT_FLAG_UI_ROW,
        Z63_MENU_AREA_SETUP, 690u, 130, 0x4914u, 0x4a14u, 0x4b14u,
        Z63_CATEGORY_PHOTO
    }
};

const z63_extension_desc_t *z63_feature_catalog(size_t *count)
{
    if (count) {
        *count = Z63_FEATURE_CATALOG_COUNT;
    }
    return k_catalog;
}
