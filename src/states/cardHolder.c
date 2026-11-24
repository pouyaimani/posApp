
#include "cardHolder.h"
#include "states.h"
#include "logger.h"
#include "sys/sys.h"
#include "lvgl.h"
#include "display.h"
#include "eventAll.h"
#include "assets.h"
#include "ui/menu.h"
#include "eventloop.h"
#include "magReader/magReader.h"
#include "statusBar/statusBar.h"
#include "phrases/phrases.h"
#include "ui/infoPage.h"
#include "txn.h"
#include "error.h"
#include "settings/settings.h"
#include "menuMgr/menuMgr.h"
#include "txnMgr/txnMgr.h"
#include "txnMgr/txnDef.h"
#include "infoMgr/infoMgr.h"

size_t                  LEN_CARDHOLDER_ITEMS;
static Menu*            menu;
static Menu*            chargeMenu;
static Menu*            kahrobaMenu;
static CardHolderItems* activeItems[LEN_MAX_CARDHOLDER_ITEMS];
static CardHolderItems* selected;

static void transactionDone(InfoResult res, void* arg) { SM_GOTO(STATE_IDLE); }

static void onPurchase() { txnMgr()->run(&purchaseTxnCfg, transactionDone); }

static void onBalance() { txnMgr()->run(&balanceTxnCfg, transactionDone); }

static void onBill() { txnMgr()->run(&billTxnCfg, transactionDone); }

static void onTopup(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    txnMgr()->run(&topupTxnCfg, transactionDone);
}

static void onVoucher(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    txnMgr()->run(&voucherTxnCfg, transactionDone);
}

static void onKahrobaPurchase(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    txnMgr()->run(&kahrobaPurchaseTxnCfg, transactionDone);
}

static void onKahrobaBalance(int idx, void* userData) {
    VAR_UNUSED(idx);
    VAR_UNUSED(userData);
    txnMgr()->run(&kahrobaBalanceTxnCfg, transactionDone);
}

void onSimCharge() {
    chargeMenu = MEM_ALLOC(sizeof(Menu));
    ui_menu_create(chargeMenu, disp()->screen, "");
    ui_menu_addItem(chargeMenu, phraseGetDef(PHRASE_TXN_TOPUP),
                    LV_TEXT_ALIGN_RIGHT, NULL, onTopup, NULL);
    ui_menu_addItem(chargeMenu, phraseGetDef(PHRASE_TXN_VOUCHER),
                    LV_TEXT_ALIGN_RIGHT, NULL, onVoucher, NULL);
    menuMgr()->run(chargeMenu, STATE_IDLE, &menuCfgBack2idleOBM);
}

void showKahrobaMenu(void* arg) {
    kahrobaMenu = MEM_ALLOC(sizeof(Menu));
    ui_menu_create(kahrobaMenu, disp()->screen, phraseGetDef(PHRASE_KAHROBA));
    ui_menu_addItem(kahrobaMenu, phraseGetDef(PHRASE_TXN_PURCHASE),
                    LV_TEXT_ALIGN_RIGHT, NULL, onKahrobaPurchase, NULL);
    ui_menu_addItem(kahrobaMenu, phraseGetDef(PHRASE_TXN_BALANCE),
                    LV_TEXT_ALIGN_RIGHT, NULL, onKahrobaBalance, NULL);
    menuMgr()->run(kahrobaMenu, STATE_IDLE, &menuCfgBack2idleOBC);
}

static CardHolderItems __cardHolderItems[] = {
    {
        .name    = "خرید",
        .enabled = true,
        .handler = onPurchase,
        .usage   = 0,
    },
    {
        .name    = "موجودی",
        .enabled = true,
        .handler = onBalance,
        .usage   = 0,
    },
    {
        .name    = "پرداخت قبض",
        .enabled = true,
        .handler = onBill,
        .usage   = 0,
    },
    {
        .name    = "خرید شارژ",
        .enabled = true,
        .handler = onSimCharge,
        .usage   = 0,
    },
};

CardHolderItems* cardHolderItems(int i) {
    RETURN_VALUE_IF_GE(i, LEN_CARDHOLDER_ITEMS, ;, NULL);
    return &__cardHolderItems[i];
}

static void createUi() {
    ui_menu_create(menu, disp()->screen, "");
    int cnt = 0;
    for (uint8_t i = 0; i < LEN_CARDHOLDER_ITEMS; i++) {
        if (cardHolderItems(i)->enabled) {
            ui_menu_addItem(menu, cardHolderItems(i)->name, LV_TEXT_ALIGN_RIGHT,
                            NULL, NULL, NULL);
            activeItems[cnt++] = cardHolderItems(i);
        }
    }
    ui_menu_hide(menu);
}

STATE_DEF_ENTER(CardHolder) {
    CardHolder* ch = (CardHolder*)getState(STATE_ID_CARD_HOLDER);
    if (!ch->isMagSwiped) {
        getEventloop()->registerChecker(magreader()->ioRead);
    } else if (settings()->terminal.directSaleEn) {
        onPurchase();
        return;
    }
    createUi();
    ui_menu_show(menu);
    statusBar()->setInfo(phraseGetDef(PHRASE_CUSTOMER));
}

STATE_DEF_EXIT(CardHolder) {
    ui_menu_hide(menu);
    infoPage()->hide();
    ui_menu_destroy(menu);
}

STATE_DEF_HANDLE(CardHolder, TimeOutEvent) {}

static void startItem() {
    statusBar()->setInfo(selected->name);
    if (selected->handler) {
        selected->handler();
    }
    selected->usage++;
}

STATE_DEF_HANDLE(CardHolder, MagEvent) {
    CardHolder* ch = (CardHolder*)getState(STATE_ID_CARD_HOLDER);
    if (!ch->isMagSwiped) {
        startItem();
        getEventloop()->unregisterChecker(magreader()->ioRead);
    }
}

STATE_DEF_HANDLE(CardHolder, KeypadEvent) {
    ui_menu_handleItem(menu, ev->key);
    CardHolder* ch = (CardHolder*)state;
    if (ev->key <= KEY_9) {
        selected = activeItems[((int)ev->key - 1)];
        if (!ch->isMagSwiped) {
            infoPage()->setData(INFO_IMG, ICON_SWIPE_CARD,
                                phraseGetDef(PHRASE_SWIPRE_CARD));
            ui_menu_hide(menu);
            infoPage()->show();
            return;
        }
        startItem();
    } else if (ev->key == KEY_ESC) {
        GOTO_IDLE();
    } else if (ev->key == KEY_ENTER) {
        selected = activeItems[menu->idx];
        if (!ch->isMagSwiped) {
            infoPage()->setData(INFO_IMG, ICON_SWIPE_CARD,
                                phraseGetDef(PHRASE_SWIPRE_CARD));
            ui_menu_hide(menu);
            infoPage()->show();
            return;
        }
        startItem();
    }
}

OOP_CTOR(CardHolder, State* parent, const char* name) {
    State_ctor(self, parent, name);
    self->base.vtable.enter         = STATE_ENTER(CardHolder);
    self->base.vtable.exit          = STATE_EXIT(CardHolder);
    self->base.vtable.handleKeypad  = STATE_HANDLE(CardHolder, KeypadEvent);
    self->base.vtable.handleTimeout = STATE_HANDLE(CardHolder, TimeOutEvent);
    self->base.vtable.handleMag     = STATE_HANDLE(CardHolder, MagEvent);

    LEN_CARDHOLDER_ITEMS =
        sizeof(__cardHolderItems) / sizeof(__cardHolderItems[0]);

    LOG_DEBUG("LEN_CARDHOLDER_ITEMS = %d", LEN_CARDHOLDER_ITEMS);
    for (uint8_t i = 0; i < LEN_CARDHOLDER_ITEMS; i++) {
        __cardHolderItems[i].enabled = settings()->terminal.chItemStatus[i];
    }

    menu = MEM_ALLOC(sizeof(*menu));
}