
#include "menuMgr.h"

#include "display.h"
#include "keypad/keypadEvent.h"
#include "font/myFont.h"
#include "logger.h"
#include "myColor.h"
#include "mylvgl.h"
#include "states.h"
#include "timeout.h"
#include "statusBar/statusBar.h"

static MenuMgr __menuMgr;

/**
 * @brief Convert a numeric keypad key to a zero-based menu item index.
 *
 * @param key Keypad key value.
 * @param outIndex Destination for the zero-based menu index.
 *
 * @return true for KEY_1 .. KEY_9, otherwise false.
 */
static bool keyToMenuIndex(int key, uint16_t* outIndex) {
    if (outIndex == NULL) {
        LOG_WARN("MenuMgr.keyToMenuIndex: outIndex is NULL, key=%d", key);
        return false;
    }

    switch (key) {
    case KEY_1:
        *outIndex = 0U;
        break;

    case KEY_2:
        *outIndex = 1U;
        break;

    case KEY_3:
        *outIndex = 2U;
        break;

    case KEY_4:
        *outIndex = 3U;
        break;

    case KEY_5:
        *outIndex = 4U;
        break;

    case KEY_6:
        *outIndex = 5U;
        break;

    case KEY_7:
        *outIndex = 6U;
        break;

    case KEY_8:
        *outIndex = 7U;
        break;

    case KEY_9:
        *outIndex = 8U;
        break;

    default:
        return false;
    }

    LOG_MENUMGR("MenuMgr.keyToMenuIndex: key=%d -> index=%u", key,
                (unsigned)*outIndex);

    return true;
}

/**
 * @brief Hide and destroy the active menu's UI resources.
 *
 * Does not free the Menu object or clear the singleton pointer.
 */
static void hideMenu(void) {
    Menu* menu = __menuMgr.menu;

    LOG_MENUMGR("MenuMgr.hideMenu: begin, menu=%p", (void*)menu);

    if (menu == NULL) {
        LOG_MENUMGR("MenuMgr.hideMenu: skipped, no active menu");
        return;
    }

    LOG_MENUMGR("MenuMgr.hideMenu: hiding UI, menu=%p", (void*)menu);
    ui_menu_hide(menu);

    LOG_MENUMGR("MenuMgr.hideMenu: destroying UI, menu=%p", (void*)menu);
    ui_menu_destroy(menu);

    LOG_MENUMGR("MenuMgr.hideMenu: completed, menu=%p", (void*)menu);
}

/**
 * @brief Destroy the active menu and optionally free its memory.
 *
 * Memory is freed only when ownsMenu is enabled.
 */
static void deleteMenu(void) {
    Menu* menu     = __menuMgr.menu;
    bool  ownsMenu = __menuMgr.cfg.ownsMenu;

    LOG_MENUMGR("MenuMgr.deleteMenu: begin, menu=%p, ownsMenu=%d", (void*)menu,
                (int)ownsMenu);

    if (menu == NULL) {
        LOG_MENUMGR("MenuMgr.deleteMenu: no active menu");
        return;
    }

    hideMenu();

    /*
     * Clear the singleton pointer after UI destruction.
     */
    __menuMgr.menu = NULL;

    LOG_MENUMGR("MenuMgr.deleteMenu: active menu pointer cleared");

    if (ownsMenu) {
        LOG_MENUMGR("MenuMgr.deleteMenu: freeing owned menu=%p", (void*)menu);

        MEM_FREE(menu);

        LOG_MENUMGR("MenuMgr.deleteMenu: owned menu memory released");
    } else {
        LOG_MENUMGR("MenuMgr.deleteMenu: caller owns menu, memory retained");
    }

    LOG_MENUMGR("MenuMgr.deleteMenu: completed");
}

/**
 * @brief Activate one menu item safely.
 *
 * Handles checked state, toggle state, callbacks, and state transitions.
 *
 * Data required after callback execution is copied beforehand because
 * callbacks may change the current state and destroy the menu.
 *
 * @param menu Menu containing the item.
 * @param idx Zero-based item index.
 */
static void activateItem(Menu* menu, uint16_t idx) {
    LOG_MENUMGR("MenuMgr.activateItem: request, menu=%p, index=%u", (void*)menu,
                (unsigned)idx);

    if (menu == NULL) {
        LOG_WARN("MenuMgr.activateItem: rejected, menu is NULL");
        return;
    }

    if (idx >= menu->cnt) {
        LOG_WARN("MenuMgr.activateItem: invalid index=%u, count=%u",
                 (unsigned)idx, (unsigned)menu->cnt);
        return;
    }

    LOG_MENUMGR("MenuMgr.activateItem: index=%u, count=%u, check=%d, toggle=%d",
                (unsigned)idx, (unsigned)menu->cnt, (int)menu->checkEnable,
                (int)menu->togglable);

    /*
     * Snapshot callback data and destination state before executing
     * application code that may destroy the menu.
     */
    MenuItemCallback_t callback  = menu->cb[idx];
    void*              userData  = menu->userData[idx];
    State*             nextState = menu->state[idx];

    if (menu->togglable) {
        LOG_MENUMGR("MenuMgr.activateItem: toggling index=%u", (unsigned)idx);

        ui_menu_toggle(menu, idx);
        goto item_callback;
    }

    if (menu->checkEnable) {
        LOG_MENUMGR("MenuMgr.activateItem: setting checked index=%u",
                    (unsigned)idx);

        ui_menu_set_checked(menu, idx);
    }

    if (menu->onlyCheckable) {
        LOG_MENUMGR("MenuMgr.activateItem: setting checked index=%u",
                    (unsigned)idx);

        ui_menu_set_checked(menu, idx);
        goto item_callback;
    }

    bool activeMenu = (__menuMgr.menu == menu);

    LOG_MENUMGR(
        "MenuMgr.activateItem: snapshot, index=%u, nextState=%p, active=%d",
        (unsigned)idx, (void*)nextState, (int)activeMenu);

    if (__menuMgr.menu != menu) {
        LOG_MENUMGR(
            "MenuMgr.activateItem: active menu changed during activation, "
            "original=%p, current=%p",
            (void*)menu, (void*)__menuMgr.menu);
    }

    if (activeMenu && (nextState != NULL)) {
        LOG_MENUMGR(
            "MenuMgr.activateItem: transitioning, index=%u, nextState=%p",
            (unsigned)idx, (void*)nextState);

        deleteMenu();

        LOG_MENUMGR("MenuMgr.activateItem: SM_GOTO(%p)", (void*)nextState);
        SM_GOTO(nextState);
    } else {
        LOG_MENUMGR(
            "MenuMgr.activateItem: no transition, active=%d, nextState=%p",
            (int)activeMenu, (void*)nextState);
        deleteMenu();
    }

    LOG_MENUMGR("MenuMgr.activateItem: snapshot, index=%u, callback=%d, "
                "userData=%p, nextState=%p, active=%d",
                (unsigned)idx, (int)(callback != NULL), userData,
                (void*)nextState, (int)activeMenu);

item_callback:

    if (callback != NULL) {
        LOG_MENUMGR("MenuMgr.activateItem: invoking callback, index=%u",
                    (unsigned)idx);

        callback(idx, userData);

        /*
         * The original Menu pointer must not be dereferenced here:
         * the callback may have destroyed it.
         */
        LOG_MENUMGR("MenuMgr.activateItem: callback returned, "
                    "index=%u, currentMenu=%p",
                    (unsigned)idx, (void*)__menuMgr.menu);
    } else {
        LOG_MENUMGR("MenuMgr.activateItem: no callback, index=%u",
                    (unsigned)idx);
    }
}

/**
 * @brief Return to idle following a menu timeout.
 *
 * @param arg Unused callback argument.
 */
void back2idle(void* arg) {
    LOG_MENUMGR("MenuMgr.back2idle: invoked, arg=%p", arg);

    VAR_UNUSED(arg);

    LOG_MENUMGR("MenuMgr.back2idle: deleting menu");
    deleteMenu();

    LOG_MENUMGR("MenuMgr.back2idle: transitioning to STATE_IDLE");
    SM_GOTO(STATE_IDLE);
}

/**
 * @brief Default configuration for dynamically allocated Menu objects.
 */
const MenuMgrCfg menuCfgBack2idleOBM = {
    .timeout   = BACK_IDLE_TMO,
    .onTimeOut = back2idle,
    .onExit    = NULL,
    .userData  = NULL,
    .ownsMenu  = true,
};

/**
 * @brief Default configuration for caller-owned Menu objects.
 */
const MenuMgrCfg menuCfgBack2idleOBC = {
    .timeout   = BACK_IDLE_TMO,
    .onTimeOut = back2idle,
    .onExit    = NULL,
    .userData  = NULL,
    .ownsMenu  = false,
};

/**
 * @brief Enter MenuMgr state.
 *
 * Arms the inactivity timeout and displays the active menu.
 */
STATE_DEF_ENTER(MenuMgr) {
    LOG_MENUMGR("MenuMgr.ENTER: begin, menu=%p, backTo=%p, timeout=%lu",
                (void*)__menuMgr.menu, (void*)__menuMgr.backTo,
                (unsigned long)__menuMgr.cfg.timeout);

    if (__menuMgr.menu == NULL) {
        LOG_WARN("MenuMgr.ENTER: no active menu, enter skipped");
        return;
    }

    LOG_MENUMGR("MenuMgr.ENTER: setting timeout=%lu",
                (unsigned long)__menuMgr.cfg.timeout);

    OOP_CALL(state, setTimeOut, __menuMgr.cfg.timeout);

    LOG_MENUMGR("MenuMgr.ENTER: showing menu=%p", (void*)__menuMgr.menu);

    statusBar()->setInfo(__menuMgr.menu->title);

    ui_menu_show(__menuMgr.menu);

    LOG_MENUMGR("MenuMgr.ENTER: completed");
}

/**
 * @brief Exit MenuMgr state and release active menu resources.
 */
STATE_DEF_EXIT(MenuMgr) {
    LOG_MENUMGR("MenuMgr.EXIT: begin, menu=%p", (void*)__menuMgr.menu);

    // deleteMenu();

    LOG_MENUMGR("MenuMgr.EXIT: completed, currentMenu=%p",
                (void*)__menuMgr.menu);
}

/**
 * @brief Handle inactivity timeout.
 *
 * Delegates timeout policy to the configured callback.
 */
STATE_DEF_HANDLE(MenuMgr, TimeOutEvent) {
    VAR_UNUSED(ev);

    LOG_MENUMGR("MenuMgr.TIMEOUT: received, menu=%p, timeout=%lu",
                (void*)__menuMgr.menu, (unsigned long)__menuMgr.cfg.timeout);

    CallBack_t callback = __menuMgr.cfg.onTimeOut;
    void*      userData = __menuMgr.cfg.userData;

    LOG_MENUMGR("MenuMgr.TIMEOUT: callback=%d, userData=%p",
                (int)(callback != NULL), userData);

    deleteMenu();

    if (callback != NULL) {
        LOG_MENUMGR("MenuMgr.TIMEOUT: invoking callback");

        callback(userData);

        LOG_MENUMGR("MenuMgr.TIMEOUT: callback returned, currentMenu=%p",
                    (void*)__menuMgr.menu);
    } else {
        LOG_WARN("MenuMgr.TIMEOUT: no timeout callback configured");
    }

    LOG_MENUMGR("MenuMgr.TIMEOUT: handling completed");
}

/**
 * @brief Handle keypad events for the active menu.
 *
 * Handles navigation, item activation, shortcuts, and exit requests.
 */
STATE_DEF_HANDLE(MenuMgr, KeypadEvent) {
    Menu*    menu      = __menuMgr.menu;
    uint16_t itemIndex = 0U;

    if (ev == NULL) {
        LOG_WARN("MenuMgr.KEYPAD: event is NULL");
        return;
    }

    LOG_MENUMGR("MenuMgr.KEYPAD: received key=%d, menu=%p", (int)ev->key,
                (void*)menu);

    if (menu == NULL) {
        LOG_WARN("MenuMgr.KEYPAD: ignored key=%d, no active menu",
                 (int)ev->key);
        return;
    }

    LOG_MENUMGR("MenuMgr.KEYPAD: current index=%u, item count=%u",
                (unsigned)menu->idx, (unsigned)menu->cnt);

    /*
     * Restart the inactivity timeout on every keypad event.
     */
    LOG_MENUMGR("MenuMgr.KEYPAD: refreshing inactivity timeout");
    OOP_CALL(state, updateTimeOut);

    /*
     * Forward keypad input to the UI navigation handler.
     */
    uint16_t previousIndex = menu->idx;

    LOG_MENUMGR("MenuMgr.KEYPAD: forwarding key=%d to ui_menu_handleItem",
                (int)ev->key);

    ui_menu_handleItem(menu, ev->key);

    LOG_MENUMGR("MenuMgr.KEYPAD: navigation result, previous=%u, current=%u",
                (unsigned)previousIndex, (unsigned)menu->idx);

    /*
     * Activate the currently highlighted item.
     */
    if (ev->key == KEY_ENTER) {
        LOG_MENUMGR("MenuMgr.KEYPAD: KEY_ENTER, activating index=%u",
                    (unsigned)menu->idx);

        activateItem(menu, menu->idx);

        LOG_MENUMGR("MenuMgr.KEYPAD: KEY_ENTER handling completed");
        return;
    }

    /*
     * Direct numeric shortcut selection.
     */
    if (keyToMenuIndex(ev->key, &itemIndex)) {
        LOG_MENUMGR("MenuMgr.KEYPAD: numeric shortcut, key=%d, index=%u",
                    (int)ev->key, (unsigned)itemIndex);

        if (itemIndex < menu->cnt) {
            LOG_MENUMGR("MenuMgr.KEYPAD: activating shortcut index=%u",
                        (unsigned)itemIndex);

            activateItem(menu, itemIndex);
        } else {
            LOG_MENUMGR("MenuMgr.KEYPAD: shortcut ignored, index=%u, count=%u",
                        (unsigned)itemIndex, (unsigned)menu->cnt);
        }

        LOG_MENUMGR("MenuMgr.KEYPAD: shortcut handling completed");
        return;
    }

    /*
     * Escape to the configured previous state.
     */
    if (ev->key == KEY_ESC) {
        LOG_MENUMGR("MenuMgr.KEYPAD: KEY_ESC received");

        CallBack_t onExit   = __menuMgr.cfg.onExit;
        void*      userData = __menuMgr.cfg.userData;
        State*     backTo   = __menuMgr.backTo;

        bool activeMenu = (__menuMgr.menu == menu);

        LOG_MENUMGR("MenuMgr.KEYPAD: exit snapshot, callback=%d, "
                    "userData=%p, backTo=%p, active=%d",
                    (int)(onExit != NULL), userData, (void*)backTo,
                    (int)activeMenu);

        LOG_MENUMGR("MenuMgr.KEYPAD: deleting menu before exit callback");
        deleteMenu();

        if (onExit != NULL) {
            LOG_MENUMGR("MenuMgr.KEYPAD: invoking onExit callback");

            onExit(userData);

            LOG_MENUMGR("MenuMgr.KEYPAD: onExit returned, currentMenu=%p",
                        (void*)__menuMgr.menu);
        } else {
            LOG_MENUMGR("MenuMgr.KEYPAD: no onExit callback");
        }

        if (activeMenu && (backTo != NULL)) {
            LOG_MENUMGR("MenuMgr.KEYPAD: KEY_ESC transitioning to backTo=%p",
                        (void*)backTo);

            SM_GOTO(backTo);
        } else {
            LOG_MENUMGR("MenuMgr.KEYPAD: KEY_ESC transition skipped, "
                        "active=%d, backTo=%p",
                        (int)activeMenu, (void*)backTo);
        }

        LOG_MENUMGR("MenuMgr.KEYPAD: KEY_ESC handling completed");
        return;
    }

    LOG_MENUMGR("MenuMgr.KEYPAD: key=%d handled as navigation/other input",
                (int)ev->key);
}

/**
 * @brief Start managing a menu.
 *
 * MenuMgr is a singleton. Reentrant menu requests are rejected.
 *
 * @param menu Menu to manage.
 * @param backTo State used when exiting the menu.
 * @param cfg Manager configuration.
 */
static void run(Menu* menu, State* backTo, const MenuMgrCfg* cfg) {
    LOG_MENUMGR("MenuMgr.run: request, menu=%p, backTo=%p, cfg=%p", (void*)menu,
                (void*)backTo, (const void*)cfg);

    if (menu == NULL) {
        LOG_WARN("MenuMgr.run: rejected, menu is NULL");
        return;
    }

    if (cfg == NULL) {
        LOG_WARN("MenuMgr.run: rejected, cfg is NULL");
        return;
    }

    if (__menuMgr.menu != NULL) {
        LOG_WARN("MenuMgr.run: rejected, another menu is active=%p",
                 (void*)__menuMgr.menu);
        return;
    }

    LOG_MENUMGR("MenuMgr.run: configuring menu=%p, count=%u, timeout=%lu, "
                "ownsMenu=%d, onTimeout=%d, onExit=%d",
                (void*)menu, (unsigned)menu->cnt, (unsigned long)cfg->timeout,
                (int)cfg->ownsMenu, (int)(cfg->onTimeOut != NULL),
                (int)(cfg->onExit != NULL));

    __menuMgr.menu   = menu;
    __menuMgr.backTo = backTo;
    __menuMgr.cfg    = *cfg;

    LOG_MENUMGR("MenuMgr.run: configuration applied, activeMenu=%p, backTo=%p",
                (void*)__menuMgr.menu, (void*)__menuMgr.backTo);

    LOG_MENUMGR("MenuMgr.run: transitioning to MenuMgr state=%p",
                (void*)&__menuMgr.state);

    SM_GOTO(&__menuMgr.state);
}

/**
 * @brief Construct a MenuMgr object.
 */
OOP_CTOR(MenuMgr) {
    LOG_MENUMGR("MenuMgr.CTOR: begin, self=%p", (void*)self);

    OOP_CALL_CTOR(State, &self->state, NULL, "menu manager");

    LOG_MENUMGR("MenuMgr.CTOR: base State constructed");

    self->state.vtable.enter         = STATE_ENTER(MenuMgr);
    self->state.vtable.exit          = STATE_EXIT(MenuMgr);
    self->state.vtable.handleKeypad  = STATE_HANDLE(MenuMgr, KeypadEvent);
    self->state.vtable.handleTimeout = STATE_HANDLE(MenuMgr, TimeOutEvent);

    self->backTo = NULL;
    self->menu   = NULL;
    self->run    = run;

    LOG_MENUMGR("MenuMgr.CTOR: completed, state=%p, run configured=%d",
                (void*)&self->state, (int)(self->run != NULL));
}

/**
 * @brief Get the lazily constructed MenuMgr singleton.
 *
 * @return Singleton MenuMgr pointer.
 */
MenuMgr* menuMgr(void) {
    CALL_ONCE(LOG_MENUMGR("MenuMgr: constructing singleton");
              OOP_CALL_CTOR(MenuMgr, &__menuMgr););

    LOG_MENUMGR("MenuMgr: singleton requested, manager=%p, activeMenu=%p",
                (void*)&__menuMgr, (void*)__menuMgr.menu);

    return &__menuMgr;
}
