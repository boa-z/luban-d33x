/*
 * Copyright (c) 2023-2024, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ArtInChip
 */

#include "../components/cookbook_comp.h"
#include "string.h"

static void cookbook_data_init(void);

static const char* additional_info = "Welcome to the recipe demo "
"provided by #ffbb00 ArTinChip #";

static const char* rice_noodle_introduce = "LiuShi Rice Noodles is a "
"distinctive traditional specialty snack "
"originating from Liuzhou, Guangxi Province, China, and is renowned "
"for its unique sour and spicy flavor. Key features include rice "
"noodles served with a broth made by simmering river snails and "
"a variety of accompaniments such as sour bamboo shoots, black "
"fungus, peanuts, pickled beans, and fried tofu skin.";

static const char *rice_noodle_cook_steps = "1: Prep the Rice Noodles: "
"Soak dried rice noodles in cold water until soft, then cook "
"according to package instructions until al dente or fully "
"cooked, rinse under cold water, and set aside.\n\n"
"2: Prepare the River Snail Soup: Clean fresh river snails "
"and lightly saute until golden; add water, ginger, star "
"anise, cinnamon bark, and bay leaves to simmer for several "
"hours. Remove snail meat, strain the broth, season it with salt and sugar.\n\n"
"3: Prepare Accompaniments: Slice sour bamboo shoots, cut tofu "
"skin into small pieces, soak and wash black fungus and "
"daylilies, blanch greens, and crush fried peanuts.\n\n"
"4: Assemble the LiuShi Rice Noodles: Place cooked "
"rice noodles in a bowl, pour over hot river snail "
"broth, then arrange sour bamboo shoots, tofu skin, "
"black fungus, daylilies, greens, and crushed peanuts on top. \n\n"
"5: Seasoning: Add chili oil, special LiuZhou sauce, light soy sauce, "
"and vinegar to taste, adjusting the level of sourness and spiciness "
"according to personal preference.\n\n"
"6: Completion: Gently mix everything together so that the noodles "
"absorb the flavors of the broth, and serve a bowl of authentic "
"LiuShi Rice Noodles.";

static const char *rice_noodle_note = "Note: Please note that this is a simplified "
"version of making LiuShi Rice Noodles, and actual preparation may "
"involve more intricate details and regional-specific cooking "
"techniques. The essence of the dish lies in the slow-cooked river "
"snail broth, which often involves unique recipes and secret methods to enhance the flavor.";

static void ui_cookbook_cb(lv_event_t *e);

static cookbook_data_t *data_rice_noodle;

lv_obj_t *cookbook_ui_create(lv_obj_t *parent)
{
    if (data_rice_noodle == NULL) {
        data_rice_noodle = (cookbook_data_t *)lv_malloc(sizeof(cookbook_data_t));
        cookbook_data_init();
    }

    lv_obj_t *cookbook_ui = lv_obj_create(parent);
    lv_obj_remove_style_all(cookbook_ui);
    lv_obj_set_size(cookbook_ui, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_scrollbar_mode(cookbook_ui, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_snap_x(cookbook_ui, LV_SCROLL_SNAP_START);

    lv_obj_t *cookbook_liushi = cookbook_comp_create(cookbook_ui);
    cookbook_comp_set_data(cookbook_liushi, data_rice_noodle);
    lv_obj_set_align(cookbook_liushi, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(cookbook_liushi, 0, 0);

    lv_obj_add_event_cb(cookbook_ui, ui_cookbook_cb, LV_EVENT_ALL, NULL);
    return cookbook_ui;
}

static void ui_cookbook_cb(lv_event_t *e)
{
    lv_event_code_t code = (lv_event_code_t)lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) {
        lv_free(data_rice_noodle);
        data_rice_noodle = NULL;
    }
}

static void cookbook_data_init(void)
{
    memset(data_rice_noodle, 0, sizeof(cookbook_data_t));
    /* head */
    strncpy(data_rice_noodle->cookbook_title, LVGL_PATH(steam_box/cookbook/cook_menu.png), sizeof(data_rice_noodle->cookbook_title) - 1);
    data_rice_noodle->cookbook_title[sizeof(data_rice_noodle->cookbook_title) - 1] = '\0';
    strncpy(data_rice_noodle->food_path, LVGL_PATH(steam_box/cookbook/liushi_noodles_img.png), sizeof(data_rice_noodle->food_path) - 1);
    data_rice_noodle->food_path[sizeof(data_rice_noodle->food_path) - 1] = '\0';
    strncpy(data_rice_noodle->additional_info, additional_info, sizeof(data_rice_noodle->additional_info) - 1);
    data_rice_noodle->additional_info[sizeof(data_rice_noodle->additional_info) - 1] = '\0';

    /* introduce */
    strncpy(data_rice_noodle->food_name, LVGL_PATH(steam_box/cookbook/liushi_noodles_name.png), sizeof(data_rice_noodle->food_name) - 1);
    data_rice_noodle->food_name[sizeof(data_rice_noodle->food_name) - 1] = '\0';
    strncpy(data_rice_noodle->food_introduction, rice_noodle_introduce, sizeof(data_rice_noodle->food_introduction) - 1);
    data_rice_noodle->food_introduction[sizeof(data_rice_noodle->food_introduction) - 1] = '\0';

    /* ingredients */
    strncpy(data_rice_noodle->main_ingredients[0], "Dried Rice Noodles", sizeof(data_rice_noodle->main_ingredients[0]) - 1);
    data_rice_noodle->main_ingredients[0][sizeof(data_rice_noodle->main_ingredients[0]) - 1] = '\0';
    strncpy(data_rice_noodle->main_ingredients_weight[0], "200g", sizeof(data_rice_noodle->main_ingredients_weight[0]) - 1);
    data_rice_noodle->main_ingredients_weight[0][sizeof(data_rice_noodle->main_ingredients_weight[0]) - 1] = '\0';
    strncpy(data_rice_noodle->main_ingredients[1], "River Snail", sizeof(data_rice_noodle->main_ingredients[1]) - 1);
    data_rice_noodle->main_ingredients[1][sizeof(data_rice_noodle->main_ingredients[1]) - 1] = '\0';
    strncpy(data_rice_noodle->main_ingredients_weight[1], " ", sizeof(data_rice_noodle->main_ingredients_weight[1]) - 1);
    data_rice_noodle->main_ingredients_weight[1][sizeof(data_rice_noodle->main_ingredients_weight[1]) - 1] = '\0';

    strncpy(data_rice_noodle->supporting_ingredients[0], "Sour Bamboo Shoots", sizeof(data_rice_noodle->supporting_ingredients[0]) - 1);
    data_rice_noodle->supporting_ingredients[0][sizeof(data_rice_noodle->supporting_ingredients[0]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[0], "50g", sizeof(data_rice_noodle->supporting_ingredients_weight[0]) - 1);
    data_rice_noodle->supporting_ingredients_weight[0][sizeof(data_rice_noodle->supporting_ingredients_weight[0]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[1], "Fried Tofu Skin", sizeof(data_rice_noodle->supporting_ingredients[1]) - 1);
    data_rice_noodle->supporting_ingredients[1][sizeof(data_rice_noodle->supporting_ingredients[1]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[1], "30g", sizeof(data_rice_noodle->supporting_ingredients_weight[1]) - 1);
    data_rice_noodle->supporting_ingredients_weight[1][sizeof(data_rice_noodle->supporting_ingredients_weight[1]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[2], "Pickled Bean Curd", sizeof(data_rice_noodle->supporting_ingredients[2]) - 1);
    data_rice_noodle->supporting_ingredients[2][sizeof(data_rice_noodle->supporting_ingredients[2]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[2], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[2]) - 1);
    data_rice_noodle->supporting_ingredients_weight[2][sizeof(data_rice_noodle->supporting_ingredients_weight[2]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[3], "Black Fungus", sizeof(data_rice_noodle->supporting_ingredients[3]) - 1);
    data_rice_noodle->supporting_ingredients[3][sizeof(data_rice_noodle->supporting_ingredients[3]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[3], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[3]) - 1);
    data_rice_noodle->supporting_ingredients_weight[3][sizeof(data_rice_noodle->supporting_ingredients_weight[3]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[4], "Daylily Bulbs", sizeof(data_rice_noodle->supporting_ingredients[4]) - 1);
    data_rice_noodle->supporting_ingredients[4][sizeof(data_rice_noodle->supporting_ingredients[4]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[4], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[4]) - 1);
    data_rice_noodle->supporting_ingredients_weight[4][sizeof(data_rice_noodle->supporting_ingredients_weight[4]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[5], "Fried Peanuts", sizeof(data_rice_noodle->supporting_ingredients[5]) - 1);
    data_rice_noodle->supporting_ingredients[5][sizeof(data_rice_noodle->supporting_ingredients[5]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[5], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[5]) - 1);
    data_rice_noodle->supporting_ingredients_weight[5][sizeof(data_rice_noodle->supporting_ingredients_weight[5]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[6], "Blanched Greens", sizeof(data_rice_noodle->supporting_ingredients[6]) - 1);
    data_rice_noodle->supporting_ingredients[6][sizeof(data_rice_noodle->supporting_ingredients[6]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[6], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[6]) - 1);
    data_rice_noodle->supporting_ingredients_weight[6][sizeof(data_rice_noodle->supporting_ingredients_weight[6]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[7], "Chili Oil", sizeof(data_rice_noodle->supporting_ingredients[7]) - 1);
    data_rice_noodle->supporting_ingredients[7][sizeof(data_rice_noodle->supporting_ingredients[7]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[7], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[7]) - 1);
    data_rice_noodle->supporting_ingredients_weight[7][sizeof(data_rice_noodle->supporting_ingredients_weight[7]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients[8], "Special LiuZhou Sauce ", sizeof(data_rice_noodle->supporting_ingredients[8]) - 1);
    data_rice_noodle->supporting_ingredients[8][sizeof(data_rice_noodle->supporting_ingredients[8]) - 1] = '\0';
    strncpy(data_rice_noodle->supporting_ingredients_weight[8], " ", sizeof(data_rice_noodle->supporting_ingredients_weight[8]) - 1);
    data_rice_noodle->supporting_ingredients_weight[8][sizeof(data_rice_noodle->supporting_ingredients_weight[8]) - 1] = '\0';

    /* cooking steps */
    strncpy(data_rice_noodle->cooking_steps, rice_noodle_cook_steps, sizeof(data_rice_noodle->cooking_steps) - 1);
    data_rice_noodle->cooking_steps[sizeof(data_rice_noodle->cooking_steps) - 1] = '\0';
    strncpy(data_rice_noodle->note, rice_noodle_note, sizeof(data_rice_noodle->note) - 1);
    data_rice_noodle->note[sizeof(data_rice_noodle->note) - 1] = '\0';
}
