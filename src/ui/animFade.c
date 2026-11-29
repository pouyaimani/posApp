
#include "animFade.h"
#include "logger.h"

#define UI_FADE_IN_MS  40U
#define UI_FADE_OUT_MS 20U

/**
 * @brief Update object opacity during animation.
 */
static void uiFadeExec(void* obj, int32_t value) {
    lv_obj_set_style_opa((lv_obj_t*)obj, (lv_opa_t)value, LV_PART_MAIN);
}

/**
 * @brief Restore default opacity after fade-in.
 */
static void uiFadeShowCompleted(lv_anim_t* anim) {
    lv_obj_t* obj = (lv_obj_t*)lv_anim_get_user_data(anim);

    if (obj == NULL)
        return;

    lv_obj_remove_local_style_prop(obj, LV_STYLE_OPA, LV_PART_MAIN);

    LOG_TRACE("animFade: show completed obj=%p", (void*)obj);
}

/**
 * @brief Hide object after fade-out completes.
 */
static void uiFadeHideCompleted(lv_anim_t* anim) {
    lv_obj_t* obj = (lv_obj_t*)lv_anim_get_user_data(anim);

    if (obj == NULL)
        return;

    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);

    lv_obj_remove_local_style_prop(obj, LV_STYLE_OPA, LV_PART_MAIN);

    LOG_TRACE("animFade: hide completed obj=%p", (void*)obj);
}

/**
 * @brief Show an object with a smooth fade-in.
 *
 * Safe to call while a fade-out is in progress.
 */
void ui_show_animated(lv_obj_t* obj) {
    if (obj == NULL)
        return;

    bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);

    /* Cancel any previous fade animation. */
    lv_anim_delete(obj, uiFadeExec);

    int32_t startOpa =
        hidden ? LV_OPA_TRANSP : lv_obj_get_style_opa(obj, LV_PART_MAIN);

    if (!hidden && startOpa >= LV_OPA_COVER)
        return;

    lv_obj_set_style_opa(obj, (lv_opa_t)startOpa, LV_PART_MAIN);

    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);

    lv_anim_t anim;
    lv_anim_init(&anim);

    lv_anim_set_var(&anim, obj);

    /* Required for completion callback */
    lv_anim_set_user_data(&anim, obj);

    lv_anim_set_exec_cb(&anim, uiFadeExec);

    lv_anim_set_values(&anim, startOpa, LV_OPA_COVER);

    lv_anim_set_duration(&anim, UI_FADE_IN_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);

    lv_anim_set_completed_cb(&anim, uiFadeShowCompleted);

    lv_anim_start(&anim);
}

/**
 * @brief Hide an object with a smooth fade-out.
 *
 * Object is hidden only after animation finishes.
 */
void ui_hide_animated(lv_obj_t* obj) {
    if (obj == NULL)
        return;

    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN))
        return;

    /* Cancel any previous fade animation. */
    lv_anim_delete(obj, uiFadeExec);

    int32_t startOpa = lv_obj_get_style_opa(obj, LV_PART_MAIN);

    lv_anim_t anim;
    lv_anim_init(&anim);

    lv_anim_set_var(&anim, obj);
    lv_anim_set_exec_cb(&anim, uiFadeExec);
    lv_anim_set_values(&anim, startOpa, LV_OPA_TRANSP);

    lv_anim_set_duration(&anim, UI_FADE_OUT_MS);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in);

    lv_anim_set_completed_cb(&anim, uiFadeHideCompleted);

    lv_anim_start(&anim);
}
