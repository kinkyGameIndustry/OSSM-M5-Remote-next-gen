#include "ui_ossm.h"

#include <stdio.h>
#include <string.h>

#include "language.h"
#include "sensation.h"
#include "ui/ui.h"

// The menu's focus order, as SquareLine made it
static void rebuildMenuGroup() {
  lv_obj_t *items[] = {ui_SDepthI, ui_SDepthF, ui_SPattern, ui_STorqe, ui_EJECTSettingButton};
  for (lv_obj_t *item : items) lv_group_remove_obj(item);
  for (lv_obj_t *item : items) {
    if (!lv_obj_has_flag(item, LV_OBJ_FLAG_HIDDEN)) lv_group_add_obj(ui_g_menue, item);
  }
}

static void show(lv_obj_t *obj, bool shown) {
  if (shown) lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

bool uiOssmShown(lv_obj_t *obj) { return !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN); }

void uiOssmApply(bool ossmRs) {
  // The menu: what ossm-rs does not support is hidden, the rest moves up
  show(ui_SDepthI, !ossmRs);
  show(ui_SDepthF, !ossmRs);
  show(ui_STorqe, !ossmRs);
  if (ossmRs) {
    lv_obj_set_width(ui_SPattern, lv_pct(80));
    lv_obj_set_pos(ui_SPattern, lv_pct(1), -30);
    lv_obj_set_y(ui_EJECTSettingButton, 20);
  } else {
    // As in src/ui/ui.c
    lv_obj_set_width(ui_SPattern, lv_pct(38));
    lv_obj_set_pos(ui_SPattern, lv_pct(-20), 20);
    lv_obj_set_y(ui_EJECTSettingButton, 60);
  }
  rebuildMenuGroup();

  // The fourth value: with ossm-rs its name and value on two lines, left of a
  // slider as wide as the others; else "Sensation:" as in src/ui/ui.c
  lv_obj_set_style_text_font(ui_SensationL, ossmRs ? &lv_font_montserrat_14 : &lv_font_montserrat_20,
                             LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_width(ui_homesensationslider, ossmRs ? 130 : 170);
  if (!ossmRs) lv_label_set_text(ui_SensationL, T_SENSATION);
}

void uiOssmShowSensation(const char *pattern, int value) {
  char text[64];
  if (sensationInert(pattern)) {
    snprintf(text, sizeof(text), "%s", sensationName(pattern));
  } else {
    char shown[24];
    sensationValue(pattern, value, shown, sizeof(shown));
    snprintf(text, sizeof(text), "%s:\n%s", sensationName(pattern), shown);
  }
  // Only when it changed: setting a label's text redraws it
  if (strcmp(lv_label_get_text(ui_SensationL), text) != 0) lv_label_set_text(ui_SensationL, text);
}
