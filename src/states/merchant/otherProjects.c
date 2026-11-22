#include "merchant.h"
#include "states/states.h"
#include "logger.h"
#include "display.h"
#include "eventAll.h"
#include "ui/menu.h"
#include "sys/sys.h"
#include "storage/storage.h"
#include "utility/utility.h"
#include "settings/settings.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "inputMgr/inputMgr.h"
#include "cardHolder.h"
#include "menuMgr/menuMgr.h"
#include "infoMgr/infoMgr.h"

static TerminalSettings* termStorage;

static Menu uiMenu;

static State* otherProjectMain;

static const Phrases_t dsc[4] = {PHRASE_FIXED_AMNT, PHRASE_AMNT_CEIL,
                                 PHRASE_DIRECT_SALE, PHRASE_EN_SERVICES};

typedef enum {
    OTH_PROJ_FIXED_AMONT = 0,
    OTH_PROJ_MAX_AMNT,
    OTH_PROJ_DIRECT_SALE,
    OTH_PROJ_EN_SERVICES,
    OTH_PROJ_ALL
} OtherProjectsItem_t;

/******************** fixed amount sub state **********************/

static int listCnt = 0;

static void enterFixedAmount();

static void enterFixedAmountComplete(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        enterFixedAmount();
    } else if (result == INPUT_RES_CANCELED) {
        SM_GOTO(otherProjectMain);
    }
}

static void enterFixedAmount() {
    if (termStorage->fixedAmountItem == FIXED_AMNT_LISTS) {
        if (listCnt > 0) {
            snprintf(termStorage->amountList[listCnt - 1], 13, "%s",
                     inmgr()->input);
            termStorage->amountListCnt = listCnt;
        }
        Phrases_t phrase;
        switch (listCnt) {
        case 0:
            phrase = PHRASE_FIRST_AMNT;
            break;
        case 1:
            phrase = PHRASE_SEC_AMNT;
            break;
        case 2:
            phrase = PHRASE_THIRD_AMNT;
            break;
        case 3: {
            phrase = PHRASE_FOURTH_AMNT;
            break;
        }
        case 4: {
            phrase = PHRASE_FIFTH_AMNT;
            break;
        }
        case 5: {
            phrase = PHRASE_SIXTH_AMNT;
            break;
        }
        case 6: {
            phrase = PHRASE_SEVENTH_AMNT;
            break;
        }
        case 7: {
            phrase = PHRASE_EIGHTH_AMNT;
            break;
        }
        case 8: {
            phrase = PHRASE_NINTH_AMNT;
            break;
        }
        case 9: {
            phrase = PHRASE_TENTH_AMNT;
            break;
        }
        case 10: {
            SM_GOTO(otherProjectMain);
            return;
        }
        default:
            return;
        }
        inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                                 .mode    = INMD_ENTER_AMOUNT,
                                 .title   = phraseGetDef(phrase),
                                 .info    = phraseGetDef(PHRASE_RIAL),
                                 .maxLen  = LEN_MAX_AMOUNT,
                                 .timeout = BACK_IDLE_TMO,
                                 .tocb    = back2idle},
                     enterFixedAmountComplete, NULL);
        inmgr()->set(INPUT_TYPE_KEYPAD, termStorage->amountList[listCnt]);
        listCnt++;
    } else if (termStorage->fixedAmountItem == FIXED_AMNT_SINGLE) {
        if (listCnt == 0) {
            inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                                     .mode    = INMD_ENTER_AMOUNT,
                                     .title   = phraseGetDef(PHRASE_AMOUNT),
                                     .info    = phraseGetDef(PHRASE_RIAL),
                                     .maxLen  = LEN_MAX_AMOUNT,
                                     .timeout = BACK_IDLE_TMO,
                                     .tocb    = back2idle},
                         enterFixedAmountComplete, NULL);
            inmgr()->set(INPUT_TYPE_KEYPAD, termStorage->amountList[10]);
            listCnt++;
        } else {
            snprintf(termStorage->amountList[10], 13, "%s", inmgr()->input);
            SM_GOTO(otherProjectMain);
        }
    } else if (termStorage->fixedAmountItem == FIXED_AMNT_VARIANT) {
        if (listCnt == 0) {
            inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                                     .mode    = INMD_ENTER_AMOUNT,
                                     .title   = phraseGetDef(PHRASE_AMOUNT),
                                     .info    = "",
                                     .maxLen  = LEN_MAX_AMOUNT,
                                     .timeout = BACK_IDLE_TMO,
                                     .tocb    = back2idle},
                         enterFixedAmountComplete, NULL);
            inmgr()->set(INPUT_TYPE_KEYPAD, termStorage->amountList[11]);
            listCnt++;
        } else {
            snprintf(termStorage->amountList[11], 13, "%s", inmgr()->input);
            SM_GOTO(otherProjectMain);
        }
    }
}

static fixedAmntCb(int idx, void* userData) {
    VAR_UNUSED(userData);
    switch (idx) {
    case 0:
        termStorage->fixedAmountItem = FIXED_AMNT_DIS;
        break;
    case 1:
        // setFixedItemToList
        termStorage->fixedAmountItem = FIXED_AMNT_LISTS;
        enterFixedAmount();
        break;
    case 2:
        // setFixedItemToSingle
        termStorage->fixedAmountItem = FIXED_AMNT_SINGLE;
        enterFixedAmount();
        break;
    case 3:
        // setFixedItemToVariant
        termStorage->fixedAmountItem = FIXED_AMNT_VARIANT;
        enterFixedAmount();
        break;

    default:
        break;
    }
}

static void fixedAmount() {
    RETURN_IF_NULL(&uiMenu, SM_GOTO(STATE_IDLE));
    ui_menu_create(&uiMenu, disp()->screen, phraseGetDef(PHRASE_FIXED_AMNT));
    uiMenu.checkEnable = true;
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, fixedAmntCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_PRICE_LIST),
                    LV_TEXT_ALIGN_RIGHT, NULL, fixedAmntCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_FIXED_AMNT),
                    LV_TEXT_ALIGN_RIGHT, NULL, fixedAmntCb, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_FIXED_WITH_COEF),
                    LV_TEXT_ALIGN_RIGHT, NULL, fixedAmntCb, NULL);
    ui_menu_set_checked(&uiMenu, termStorage->fixedAmountItem);
    listCnt = 0;
    menuMgr()->run(&uiMenu, otherProjectMain, &menuCfgBack2idleOBC);
}

/******************** max amount sub state **********************/

static void disMaxAmnt(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    termStorage->maxAmntEnable = false;
    SM_GOTO(otherProjectMain);
}

static void enterMaxAmountComplete(InputResult result, void* userData) {
    if (result == INPUT_RES_FINISHED) {
        infoMgrsetCommon(otherProjectMain, otherProjectMain);
        infoMgr()->run(INFO_SUCCESS, &infoFinishCtx,
                       phraseGetDef(PHRASE_ACTIVATE_SUC), "");
        termStorage->maxAmntEnable = true;
        snprintf(termStorage->maxAmnt, 13, "%s", inmgr()->input);
    } else if (result == INPUT_RES_CANCELED) {
        SM_GOTO(otherProjectMain);
    }
}

static void enterMaxAmnt() {
    inmgr()->run(&(InputCfg){.type    = INPUT_TYPE_KEYPAD,
                             .mode    = INMD_ENTER_AMOUNT,
                             .title   = phraseGetDef(PHRASE_AMNT_CEIL),
                             .info    = phraseGetDef(PHRASE_RIAL),
                             .maxLen  = LEN_MAX_AMOUNT,
                             .timeout = BACK_IDLE_TMO,
                             .tocb    = back2idle},
                 enterMaxAmountComplete, NULL);
    inmgr()->set(INPUT_TYPE_KEYPAD, termStorage->maxAmnt);
}

static void maxAmount() {
    RETURN_IF_NULL(&uiMenu, SM_GOTO(STATE_IDLE));
    ui_menu_create(&uiMenu, disp()->screen, phraseGetDef(PHRASE_AMNT_CEIL));
    uiMenu.checkEnable = true;
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_ENABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, enterMaxAmnt, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, disMaxAmnt, NULL);
    if (termStorage->maxAmntEnable) {
        ui_menu_set_checked(&uiMenu, 0);
    } else {
        ui_menu_set_checked(&uiMenu, 1);
    }
    menuMgr()->run(&uiMenu, otherProjectMain, &menuCfgBack2idleOBC);
}

/******************** direct sale sub state **********************/

static void changeDirectSale(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    termStorage->directSaleEn = !idx;
}

static void directSale(DirectSale) {
    RETURN_IF_NULL(&uiMenu, SM_GOTO(STATE_IDLE));
    ui_menu_create(&uiMenu, disp()->screen, phraseGetDef(PHRASE_DIRECT_SALE));
    uiMenu.onlyCheckable = true;
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_ENABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, changeDirectSale, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(PHRASE_DISABLE), LV_TEXT_ALIGN_RIGHT,
                    NULL, changeDirectSale, NULL);
    ui_menu_set_checked(&uiMenu, termStorage->directSaleEn ? 0 : 1);

    menuMgr()->run(&uiMenu, otherProjectMain, &menuCfgBack2idleOBC);
}

/******************** enable services sub state **********************/

static void saveServiceStatus(void* arg) {
    settings()->save();
    SM_GOTO(otherProjectMain);
}

static void setServiceStat(int idx, void* userData) {
    cardHolderItems(idx)->enabled  = uiMenu.toggle[idx];
    termStorage->chItemStatus[idx] = uiMenu.toggle[idx];
}

static void enableServices() {
    static MenuMgrCfg menuCfg = {
        .timeout   = BACK_IDLE_TMO,
        .onTimeOut = back2idle,
        .onExit    = saveServiceStatus,
        .userData  = NULL,
        .ownsMenu  = true,
    };

    ui_menu_togglable(&uiMenu, disp()->screen,
                      phraseGetDef(PHRASE_EN_SERVICES));

    LOG_TRACE("enableServices: items count=%u", (unsigned)LEN_CARDHOLDER_ITEMS);

    for (size_t i = 0; i < LEN_CARDHOLDER_ITEMS; i++) {

        const char* name = cardHolderItems(i)->name;

        LOG_TRACE("enableServices: adding item=%u namePtr=%p", (unsigned)i,
                  (const void*)name);

        if (name == NULL) {
            LOG_ERROR("enableServices: NULL name at index=%u", (unsigned)i);
            continue;
        }

        ui_menu_add_on_off_item(&uiMenu, name, cardHolderItems(i)->enabled,
                                NULL, setServiceStat, NULL);

        LOG_TRACE("enableServices: item=%u processed", (unsigned)i);
    }

    menuMgr()->run(&uiMenu, otherProjectMain, &menuCfg);
}

/*********************** other project state **************************/

static void saveSettings() { settings()->save(); }

STATE_DEF_ENTER(OtherProjects) {
    RETURN_IF_NULL(&uiMenu, SM_GOTO(STATE_IDLE));
    ui_menu_create(&uiMenu, disp()->screen,
                   phraseGetDef(PHRASE_SPECEFIC_PROJECT));
    ui_menu_addItem(&uiMenu, phraseGetDef(dsc[OTH_PROJ_FIXED_AMONT]),
                    LV_TEXT_ALIGN_RIGHT, NULL, fixedAmount, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(dsc[OTH_PROJ_MAX_AMNT]),
                    LV_TEXT_ALIGN_RIGHT, NULL, maxAmount, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(dsc[OTH_PROJ_DIRECT_SALE]),
                    LV_TEXT_ALIGN_RIGHT, NULL, directSale, NULL);
    ui_menu_addItem(&uiMenu, phraseGetDef(dsc[OTH_PROJ_EN_SERVICES]),
                    LV_TEXT_ALIGN_RIGHT, NULL, enableServices, NULL);
    MenuMgrCfg cfg = menuCfgBack2idleOBC;
    cfg.onExit     = saveSettings;
    menuMgr()->run(&uiMenu, state->parent, &cfg);
}

OOP_CTOR(OtherProjects, State* parent, const char* name) {
    OOP_CALL_CTOR(State, self, parent, "Other Projects");
    self->base.vtable.enter = STATE_ENTER(OtherProjects);

    otherProjectMain = self;
    termStorage      = &settings()->terminal;
}