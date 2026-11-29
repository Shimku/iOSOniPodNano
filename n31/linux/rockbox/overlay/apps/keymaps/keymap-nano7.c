/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 Nikita Shimkus
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/
/*
 * Button mapping for the iPod nano 7G (Linux): five buttons and the touch
 * screen (lists, menus and the playing screen work by touch too).
 *   Vol + / Vol -   up / down in lists; volume on the playing screen
 *   Play/Pause      select (hold: context menu); play / pause
 *   Home            back (on the playing screen: back to the list)
 *   Power           main menu: go to the playing screen; hold: power off
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "config.h"
#include "action.h"
#include "button.h"
#include "settings.h"

static const struct button_mapping button_context_standard[] =
{
    { ACTION_STD_PREV,       BUTTON_VOL_UP,                    BUTTON_NONE },
    { ACTION_STD_PREVREPEAT, BUTTON_VOL_UP | BUTTON_REPEAT,    BUTTON_NONE },
    { ACTION_STD_NEXT,       BUTTON_VOL_DOWN,                  BUTTON_NONE },
    { ACTION_STD_NEXTREPEAT, BUTTON_VOL_DOWN | BUTTON_REPEAT,  BUTTON_NONE },
    { ACTION_STD_OK,         BUTTON_PLAY | BUTTON_REL,         BUTTON_PLAY },
    { ACTION_STD_CONTEXT,    BUTTON_PLAY | BUTTON_REPEAT,      BUTTON_PLAY },
    { ACTION_STD_CANCEL,     BUTTON_HOME | BUTTON_REL,         BUTTON_HOME },

    /* touch screen, 3 x 3 grid mode */
    { ACTION_STD_PREV,       BUTTON_TOPMIDDLE,                 BUTTON_NONE },
    { ACTION_STD_PREVREPEAT, BUTTON_TOPMIDDLE | BUTTON_REPEAT, BUTTON_NONE },
    { ACTION_STD_NEXT,       BUTTON_BOTTOMMIDDLE,              BUTTON_NONE },
    { ACTION_STD_NEXTREPEAT, BUTTON_BOTTOMMIDDLE|BUTTON_REPEAT,BUTTON_NONE },
    { ACTION_STD_OK,         BUTTON_CENTER | BUTTON_REL,       BUTTON_CENTER },
    { ACTION_STD_OK,         BUTTON_MIDRIGHT | BUTTON_REL,     BUTTON_MIDRIGHT },
    { ACTION_STD_CONTEXT,    BUTTON_CENTER | BUTTON_REPEAT,    BUTTON_CENTER },
    { ACTION_STD_CANCEL,     BUTTON_MIDLEFT | BUTTON_REL,      BUTTON_MIDLEFT },
    { ACTION_STD_MENU,       BUTTON_TOPLEFT | BUTTON_REL,      BUTTON_TOPLEFT },

    LAST_ITEM_IN_LIST
};

static const struct button_mapping button_context_wps[] =
{
    { ACTION_WPS_PLAY,     BUTTON_PLAY | BUTTON_REL,         BUTTON_PLAY },
    { ACTION_WPS_CONTEXT,  BUTTON_PLAY | BUTTON_REPEAT,      BUTTON_PLAY },
    { ACTION_WPS_VOLUP,    BUTTON_VOL_UP,                    BUTTON_NONE },
    { ACTION_WPS_VOLUP,    BUTTON_VOL_UP | BUTTON_REPEAT,    BUTTON_NONE },
    { ACTION_WPS_VOLDOWN,  BUTTON_VOL_DOWN,                  BUTTON_NONE },
    { ACTION_WPS_VOLDOWN,  BUTTON_VOL_DOWN | BUTTON_REPEAT,  BUTTON_NONE },
    { ACTION_WPS_BROWSE,   BUTTON_HOME | BUTTON_REL,         BUTTON_HOME },
    { ACTION_WPS_MENU,     BUTTON_HOME | BUTTON_REPEAT,      BUTTON_HOME },

    /* touch screen, 3 x 3 grid mode */
    { ACTION_WPS_PLAY,     BUTTON_CENTER | BUTTON_REL,       BUTTON_CENTER },
    { ACTION_WPS_SKIPPREV, BUTTON_MIDLEFT | BUTTON_REL,      BUTTON_MIDLEFT },
    { ACTION_WPS_SKIPNEXT, BUTTON_MIDRIGHT | BUTTON_REL,     BUTTON_MIDRIGHT },
    { ACTION_WPS_VOLUP,    BUTTON_TOPMIDDLE,                 BUTTON_NONE },
    { ACTION_WPS_VOLDOWN,  BUTTON_BOTTOMMIDDLE,              BUTTON_NONE },
    { ACTION_WPS_BROWSE,   BUTTON_TOPLEFT | BUTTON_REL,      BUTTON_TOPLEFT },
    { ACTION_WPS_MENU,     BUTTON_TOPRIGHT | BUTTON_REL,     BUTTON_TOPRIGHT },

    LAST_ITEM_IN_LIST
};

static const struct button_mapping button_context_list[] =
{
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_STD),
};

static const struct button_mapping button_context_tree[] =
{
    { ACTION_TREE_WPS,     BUTTON_POWER | BUTTON_REL,        BUTTON_POWER },
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_LIST),
};

static const struct button_mapping button_context_listtree_scroll[] =
{
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_CUSTOM | CONTEXT_TREE),
};

static const struct button_mapping button_context_mainmenu[] =
{
    { ACTION_TREE_WPS,     BUTTON_POWER | BUTTON_REL,        BUTTON_POWER },
    { ACTION_TREE_WPS,     BUTTON_HOME | BUTTON_REL,         BUTTON_HOME },
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_TREE),
};

static const struct button_mapping button_context_settings[] =
{
    { ACTION_SETTINGS_INC,       BUTTON_VOL_UP,                   BUTTON_NONE },
    { ACTION_SETTINGS_INCREPEAT, BUTTON_VOL_UP | BUTTON_REPEAT,   BUTTON_NONE },
    { ACTION_SETTINGS_DEC,       BUTTON_VOL_DOWN,                 BUTTON_NONE },
    { ACTION_SETTINGS_DECREPEAT, BUTTON_VOL_DOWN | BUTTON_REPEAT, BUTTON_NONE },
    { ACTION_SETTINGS_INC,       BUTTON_TOPMIDDLE,                BUTTON_NONE },
    { ACTION_SETTINGS_DEC,       BUTTON_BOTTOMMIDDLE,             BUTTON_NONE },
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_STD),
};

static const struct button_mapping button_context_yesno[] =
{
    { ACTION_YESNO_ACCEPT, BUTTON_PLAY | BUTTON_REL,   BUTTON_PLAY },
    { ACTION_YESNO_ACCEPT, BUTTON_CENTER | BUTTON_REL, BUTTON_CENTER },
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_STD),
};

static const struct button_mapping button_context_keyboard[] =
{
    { ACTION_KBD_LEFT,     BUTTON_VOL_UP,              BUTTON_NONE },
    { ACTION_KBD_RIGHT,    BUTTON_VOL_DOWN,            BUTTON_NONE },
    { ACTION_KBD_SELECT,   BUTTON_PLAY | BUTTON_REL,   BUTTON_PLAY },
    { ACTION_KBD_DONE,     BUTTON_PLAY | BUTTON_REPEAT,BUTTON_PLAY },
    { ACTION_KBD_ABORT,    BUTTON_HOME | BUTTON_REL,   BUTTON_HOME },
    LAST_ITEM_IN_LIST
};

static const struct button_mapping button_context_pitchscreen[] =
{
    { ACTION_PS_INC_SMALL, BUTTON_VOL_UP,              BUTTON_NONE },
    { ACTION_PS_DEC_SMALL, BUTTON_VOL_DOWN,            BUTTON_NONE },
    { ACTION_PS_EXIT,      BUTTON_HOME | BUTTON_REL,   BUTTON_HOME },
    LAST_ITEM_IN_LIST__NEXTLIST(CONTEXT_STD)
};

const struct button_mapping* target_get_context_mapping(int context)
{
    switch (context)
    {
        case CONTEXT_STD:                    return button_context_standard;
        case CONTEXT_WPS:                    return button_context_wps;
        case CONTEXT_LIST:                   return button_context_list;
        case CONTEXT_MAINMENU:               return button_context_mainmenu;
        case CONTEXT_CUSTOM | CONTEXT_TREE:  return button_context_tree;
        case CONTEXT_TREE:                   return button_context_listtree_scroll;
        case CONTEXT_SETTINGS:
        case CONTEXT_SETTINGS_COLOURCHOOSER:
        case CONTEXT_SETTINGS_EQ:
        case CONTEXT_SETTINGS_TIME:
        case CONTEXT_CUSTOM | CONTEXT_SETTINGS:
        case CONTEXT_SETTINGS_RECTRIGGER:    return button_context_settings;
        case CONTEXT_YESNOSCREEN:            return button_context_yesno;
        case CONTEXT_KEYBOARD:               return button_context_keyboard;
        case CONTEXT_PITCHSCREEN:            return button_context_pitchscreen;
        case CONTEXT_BOOKMARKSCREEN:
        case CONTEXT_QUICKSCREEN:            return button_context_list;
    }
    return button_context_standard;
}
