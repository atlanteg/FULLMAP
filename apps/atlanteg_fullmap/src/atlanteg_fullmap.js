// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
/**
 * atlanteg_fullmap - the control panel for the native
 * fullmap-map tool, which puts the CarPlay cluster map on the instrument
 * cluster. It drives the tool entirely from the HMI, so no shell is needed.
 *
 * The main page, one LT_State_Wide list in four sections, each under a
 * header row: General, HUD, CarPlay, Android Auto, then the restart's two
 * rows. General: Show on (a drop-down of Cluster, HUD, both and Off), the Own
 * settings for this driver checkbox (profile_sync.js; greyed while no driver
 * profile is detected), Cluster map (the shared render's map), the Hide
 * BMW's turn box checkbox (the render's setting; a press asks the render to
 * flip it), Logs. HUD: HUD map (the map
 * on the HUD), the Keep HUD map over BMW's pop-ups checkbox, the Size
 * slider, Position with Move left, Move right, Move up, Move down and
 * Centre; the checkbox, the slider and the position buttons are greyed
 * while the HUD is off or disabled after errors. CarPlay and Android Auto
 * have the same rows: Status, Patch, Remove patch; CarPlay adds CarPlay
 * Wi-Fi (the band, 5 GHz or 2.4 GHz) and, on 2.4 GHz, the line under it;
 * Android Auto adds Zoom with Zoom out and Zoom in, and the Hide phone's
 * turn card checkbox. Info rows read "Name: Value"; every on/off setting is
 * a checkbox. One that cannot act now is greyed, and while patchd runs any
 * operation every operation is. Every row stays on the page but four, the
 * only rows shown and hidden: CarPlay Wi-Fi while CarPlay runs over Wi-Fi
 * and patchd knows the band, and its line on 2.4 GHz, CarPlay's last two
 * (only Android Auto's rows move); Restart head unit while a written change
 * waits for the next head-unit start, and the Restart row while it has
 * something to say, the page's last two (no row moves). Once patched, the
 * render puts the map on the cluster whenever the phone streams it, with no
 * button.
 *
 * The Logs page (logs_control.js): Start capture and the Capture row, Save
 * logs and the Saved logs row, the QR code of the address a phone on the
 * car's hotspot downloads the saved archives from, that address, and the
 * archives. The app holds the logs socket while the page is visible; the QR
 * code is a PNG in QR_DIR (RAM), replaced when the address changes.
 *
 * CarPlay's Patch button is enabled for an unpatched or unknown state and Remove
 * patch for a patch, both only with no change pending (waze_cluster_control.js
 * canEnable/canDisable); capture is enabled while the patch daemon is
 * reachable. The app connects both sockets while one of its pages is visible
 * and closes them when it is hidden or the app shuts down; the tools keep
 * running. Moving between its pages hides one before the other shows, so a
 * hide counts only after HIDE_SETTLE_MS. waze_cluster_control.js holds the
 * protocol.
 *
 * Every word on both pages is in the HMI's display language (src/i18n.js),
 * read from HMIContext at start and on each change, which writes every row
 * again; English until then, and without it. The tile's name and the Logs
 * page's title are string ids the HMI shows itself (the RHMI text files).
 */
'use strict';

const fs = require('fs');
const os = require('os');
const path = require('path');
const OnlineApp = require('oap-sdk/src/core/OnlineApp.js');
const logging = require('oap-sdk/src/logging/logging');
const someipBuilders = require('oap-sdk/src/someip/someipBuilders');
const i18n = require('./i18n.js');
const { WazeClusterControl, ZOOM_STEP, SHOWN_ON, MAP_ZOOM_LEVELS, HUD_ZOOM_LEVELS, CARD_PRESETS, CARD_PRESET_WORDS, CARD_NAMES, CARD_TOGGLE_NAMES, CARD_NAME_WORDS, MAP_COLOURS, ID7_PANEL_RENDERERS, TURN_CARD_SIZES } =
    require('./waze_cluster_control.js');
const { LogsControl, ROWS: LOGS_ROWS } = require('./logs_control.js');
const { qrPng } = require('./qr.js');
const { turnCardPreview } = require('./turn_card_preview.js');
const { ProfileSync, sessionReader } = require('./profile_sync.js');
const speedSource = require('./speed_source.js');

const logger = logging.getSDKLogger();

const STATE_NAME = 'ST_OnlineApps_Fullmap';
const STATUS_NAME = 'wocStatus';
const CLUSTER_STATUS_NAME = 'wocClusterStatus';
const RESTART_NAME = 'wocRestart';
const RESTART_STATUS_NAME = 'wocRestartStatus';
const WIFI_NAME = 'wocWifi';
const WIFI_HINT_NAME = 'wocWifiHint';
const GUIDE_NAME = 'wocGuide';
const HEAD_GENERAL_NAME = 'wocHeadGeneral';
const HEAD_HUD_NAME = 'wocHeadHud';
const HUD_NAME = 'wocHud';
const HUD_KEEP_NAME = 'wocHudKeep';
const SHOW_ON_NAME = 'wocShowOn';
const FULLMAP_LANGUAGE_NAME = 'wocFullmapLanguage';
const OVERSPEED_ALERT_NAME = 'wocOverspeedAlert';
const PROFILE_NAME = 'wocProfile';
const HUD_SIZE_NAME = 'wocHudSize';
const HUD_ZOOM_NAME = 'wocHudZoom';
const HUD_POS_NAME = 'wocHudPos';
const HUD_MOVE_NAMES = { left: 'wocHudLeft', right: 'wocHudRight', up: 'wocHudUp', down: 'wocHudDown' };
const HUD_CENTRE_NAME = 'wocHudCentre';
const HEAD_FULLVIEW_NAME = 'wocHeadFullview';
const FULLSCREEN_RETRY_NAME = 'wocFullscreenRetry';
const FULLSCREEN_RETRY_HINT = 'wocFullscreenRetryHint';
const PANEL_RENDERER_NAME = 'wocPanelRenderer';
const AURA_SHIFTED_EDGE_NAME = 'wocAuraShiftedEdge';
const PANEL_RENDERER_HINT = 'wocPanelRendererHint';
const SPEED_LIMIT_SHADE_NAME = 'wocSpeedLimitShade';
const FULLVIEW_CAR_NAME = 'wocFullviewCar';
const HEAD_CARDS_NAME = 'wocHeadCards';
const HEAD_CARPLAY_NAME = 'wocHeadCarPlay';
const CARD_ON_NAMES = { speed: 'wocCardSpeed', turn: 'wocCardTurn', trip: 'wocCardTrip', bc: 'wocCardBc' };
const TURN_CARD_SIZE = 'wocTurnCardSize';
const TURN_CARD_PREVIEW_LABEL = 'wocTurnCardPreviewLabel';
const TURN_CARD_PREVIEW = 'wocTurnCardPreview';
const MAP_COLOURS_NAME = 'wocMapColours';
const CARD_PRESET_NAME = 'wocCardPreset';
const CARD_WHICH_NAME = 'wocCardWhich';
const CARD_AT_NAME = 'wocCardAt';
const CARD_MOVE_NAMES = { left: 'wocCardLeft', right: 'wocCardRight', up: 'wocCardUp', down: 'wocCardDown' };
const CARD_RESET_NAME = 'wocCardReset';
/* The engine's off mode stays reachable through Show on. */
const MODE_BUTTONS = {
    'panel-safe': 'wocModeImmersive',
    'panel-soft': 'wocModeSoftEdge',
    'panel-extended': 'wocModeMapExtension',
    'stock': 'wocModeStandard',
    'classic': 'wocModeClassic'
};
const MODE_WORDS = {
    'panel-safe': 'Immersive fullscreen',
    'panel-soft': 'Fullscreen with soft edge',
    'panel-extended': 'Fullscreen with map extension',
    'stock': 'Standard view',
    'classic': 'Classic'
};
const MAP_SCALE_NAME = 'wocMapScale';
const CAPTURE_NAME = 'wocCapture';
const CAPTURE_STATUS = 'wocCaptureStatus';
const NAV_CARDS_NAME = 'wocNavCards';
const NAV_HUD_NAME = 'wocNavHud';
const CARDS_STATE = 'ST_OnlineApps_FullmapCards';
const CARDS_TITLE_NAME = 'wocCardsTitle';
const HUD_STATE = 'ST_OnlineApps_FullmapHud';
const HUD_TITLE_NAME = 'wocHudTitle';
const ABOUT_STATE = 'ST_OnlineApps_FullmapAbout';
const NAV_ABOUT_NAME = 'wocNavAbout';
const ABOUT_TITLE_NAME = 'wocAboutTitle';
const ABOUT_VERSION_NAME = 'wocAboutVersion';
const LOGS_NAME = 'wocLogs';
const LOGS_STATE = 'ST_OnlineApps_FullmapLogs';
const LOGS_SAVE = 'wocLogsSave';
const LOGS_USB = 'wocLogsUsb';
const LOGS_SEND = 'wocLogsSend';
const LOGS_SEND_INFO = 'wocLogsSendInfo';
const LOGS_SEND_STATUS = 'wocLogsSendStatus';
const LOGS_STATUS = 'wocLogsStatus';
const LOGS_QR = 'wocLogsQr';
const LOGS_URL = 'wocLogsUrl';
const LOGS_ROW_NAMES = Array.from({ length: LOGS_ROWS }, (_, i) => `wocLogsRow${i + 1}`);
const ROW_CHARS = 90;
const PRESS_DEDUPE_MS = 400;
const HIDE_SETTLE_MS = 800;
const HMI_CONTEXT = ['de.bmw.infotainment.hmi.hmicontext.HMIContext', 'HMI_CID'];
const { t } = i18n;
const QR_DIR = path.join(fs.existsSync('/dev/shm') ? '/dev/shm' : os.tmpdir(),
    `atlanteg_fullmap_qr_${typeof process.getuid === 'function' ? process.getuid() : 'x'}`);
let nextGraphicFile = 0;

/* A line as one row: no line breaks, at most ROW_CHARS characters. */
function oneRow(line) {
    const flat = line.replace(/\s+/g, ' ');
    return flat.length > ROW_CHARS ? `${flat.slice(0, ROW_CHARS - 1)}…` : flat;
}

/* RHMI event values arrive as booleans, or as 1/0 on some HMIs. */
function isTrue(raw) {
    return raw === true || raw === 'true' || raw === 1 || raw === '1';
}

class WazeClusterApp extends OnlineApp {
    constructor() {
        super();
        this._state = null;
        this._cardsState = null;
        this._hudState = null;
        this._logsState = null;
        this._components = {};
        this._actionById = {};
        this._lastPress = {};
        this._written = {};
        this._visible = false;
        this._pages = { main: false, cards: false, hud: false, logs: false, about: false };
        this._shownPage = 'main';   /* the page last shown, which shows again when the app does */
        this._hideTimer = null;
        this._qr = { value: undefined, file: null, chain: Promise.resolve() };
        this._turnPreview = { value: undefined, file: null, chain: Promise.resolve() };
        this._sawForeground = false;
        /* the card the Move buttons act on: the page's own choice, never sent */
        this._cardWhich = CARD_NAMES[0];
        this._shutdownPromise = null;
        this._control = new WazeClusterControl({ log: logger });
        this._control.on('change', () => {
            const status = this._control.renderStatus;
            const changed = status && i18n.setLanguageMode(status.fullmap_language);
            this._render();
            if (changed) this._renderLogs();
        });
        this._logs = new LogsControl({ log: logger });
        this._logs.on('change', () => this._renderLogs());
        /* the map settings per driver profile, page shown or not */
        this._profiles = new ProfileSync({ control: this._control, personal: true, log: logger,
            readProfile: sessionReader(someipBuilders, logger, { emptyAccount: true }) });
        this._profiles.on('change', () => this._render());

        this.on('initialized', () => {
            this._appInitialized()
                .catch((err) => logger.error(`atlanteg_fullmap init failed: ${err && err.message}`));
        });
        this.on('shutdown', (reason) => this._handleShutdown(reason));
        this.on('error', (err) => logger.warn(`OnlineApp error: ${err && err.message}`));
        this.on('entryPointExecute', (uuid) => this._onEntryPointExecute(uuid));
        this.on('changeVisibility', (data) => {
            if (data && data.visible === false) {
                this._setVisible(false);
            }
        });
    }

    _appInitialized() {
        logger.info(`atlanteg_fullmap ${this.getAppId()} v${this._packageJson.version} starting`);
        this._profiles.start();
        /* The speed pod is fed whether or not a page is visible: the shared
         * file keeps the reading going after _setVisible closes the sockets. */
        this._speed = speedSource.watch(someipBuilders, this._control, logger);
        if (!this.rhmiApplication) {
            logger.info('no RhmiApplication for this start reason; initializing without a screen');
            return this.initialized();
        }
        const foregroundStart = this._startedForeground();
        return this._setupRhmi()
            .then(() => this._setupLanguage())
            .then(() => this._registerEntryPoints())
            .then(() => {
                // The shared speed file this app writes every 2 s is the
                // in-app redundancy for the fullscreen speed pod; it has to
                // keep running after the driver leaves the settings page.
                // Declare ACTIVE for every start reason, not only a foreground
                // one, so the manager does not stop the process while hidden.
                // (fullmap-map-speed.service is the primary, standalone
                // feed -- see native/fullmap-map/tools/woc_speed_source.js.)
                try {
                    this.registerActive();
                } catch (e) {
                    logger.warn(`registerActive failed: ${e && e.message}`);
                }
                return this.initialized();
            })
            .then(() => {
                if (foregroundStart) {
                    this._sawForeground = true;
                    this._setVisible(true);
                }
                const lastUuid = this.getLastExecutedEntryPointUuid &&
                    this.getLastExecutedEntryPointUuid();
                return lastUuid ? this._onEntryPointExecute(lastUuid) : undefined;
            });
    }

    _startedForeground() {
        const FOREGROUND_REASONS = ['ENTRY_POINT', 'LUM', 'BOOKMARK',
            'START_WIDGET', 'TRIGGER_HMI', 'SPEECH_COMMAND'];
        const data = this.getVisibilityData && this.getVisibilityData();
        const reason = (data && data.reason) || this.startReason;
        return FOREGROUND_REASONS.includes(reason);
    }

    /* ---- RHMI ---- */
    _setupRhmi() {
        const rhmi = this.rhmiApplication;
        this._state = rhmi.getByName(STATE_NAME);
        this._cardsState = rhmi.getByName(CARDS_STATE);
        this._hudState = rhmi.getByName(HUD_STATE);
        this._logsState = rhmi.getByName(LOGS_STATE);
        this._aboutState = rhmi.getByName(ABOUT_STATE);
        if (!this._state || !this._cardsState || !this._hudState || !this._logsState || !this._aboutState) {
            return Promise.reject(new Error(`uiDescription lacks one of ${STATE_NAME}, ${CARDS_STATE}, ${HUD_STATE}, ${LOGS_STATE}, ${ABOUT_STATE}`));
        }
        const names = [STATUS_NAME, CLUSTER_STATUS_NAME, RESTART_STATUS_NAME, WIFI_NAME, WIFI_HINT_NAME, RESTART_NAME, GUIDE_NAME,
            HEAD_GENERAL_NAME, HEAD_HUD_NAME, HEAD_CARPLAY_NAME, SHOW_ON_NAME, FULLMAP_LANGUAGE_NAME, OVERSPEED_ALERT_NAME, PROFILE_NAME, HUD_NAME, HUD_KEEP_NAME, HUD_SIZE_NAME, HUD_POS_NAME,
            HEAD_FULLVIEW_NAME, FULLSCREEN_RETRY_NAME, FULLSCREEN_RETRY_HINT, SPEED_LIMIT_SHADE_NAME, FULLVIEW_CAR_NAME,
            HEAD_CARDS_NAME, CARD_PRESET_NAME, CARD_WHICH_NAME, CARD_AT_NAME,
            CARD_RESET_NAME, MAP_SCALE_NAME]
            .concat(Object.values(HUD_MOVE_NAMES),
                Object.values(MODE_BUTTONS),
                Object.values(CARD_ON_NAMES),
                Object.values(CARD_MOVE_NAMES),
                [HUD_CENTRE_NAME, CAPTURE_NAME, CAPTURE_STATUS,
                NAV_CARDS_NAME, NAV_HUD_NAME, CARDS_TITLE_NAME, HUD_TITLE_NAME,
                NAV_ABOUT_NAME, ABOUT_TITLE_NAME, ABOUT_VERSION_NAME,
                LOGS_NAME, LOGS_SAVE, LOGS_USB, LOGS_SEND, LOGS_SEND_INFO, LOGS_SEND_STATUS,
                LOGS_STATUS, LOGS_QR, LOGS_URL], LOGS_ROW_NAMES);
        names.forEach((name) => { this._components[name] = rhmi.getByName(name); });
        this._components[MAP_COLOURS_NAME] = rhmi.getByName(MAP_COLOURS_NAME);
        this._components[PANEL_RENDERER_NAME] = rhmi.getByName(PANEL_RENDERER_NAME);
        this._components[AURA_SHIFTED_EDGE_NAME] = rhmi.getByName(AURA_SHIFTED_EDGE_NAME);
        this._components[PANEL_RENDERER_HINT] = rhmi.getByName(PANEL_RENDERER_HINT);
        [HUD_ZOOM_NAME, TURN_CARD_SIZE, TURN_CARD_PREVIEW_LABEL, TURN_CARD_PREVIEW].forEach((name) => {
            this._components[name] = rhmi.getByName(name);
        });
        const missing = names.filter((name) => !this._components[name]);
        if (missing.length) {
            return Promise.reject(new Error(`uiDescription lacks ${missing.join(', ')}`));
        }
        this._bind(RESTART_NAME, () => this._control.requestRestart());
        this._bind(FULLSCREEN_RETRY_NAME, () => this._control.retryFullscreen());
        this._bind(OVERSPEED_ALERT_NAME, () => {
            delete this._written[`selected:${OVERSPEED_ALERT_NAME}`];
            if (!this._control.toggleOverspeedAlert()) this._render();
        });
        this._bind(GUIDE_NAME, () => {
            /* the HMI ticks or unticks the box itself; the render's answer
             * decides what it shows */
            delete this._written[`selected:${GUIDE_NAME}`];
            this._control.toggleGuidance();
        });
        this._bind(SPEED_LIMIT_SHADE_NAME, () => {
            delete this._written[`selected:${SPEED_LIMIT_SHADE_NAME}`];
            this._control.toggleSpeedLimitShade();
            this._render();
        });
        this._bind(HUD_KEEP_NAME, () => {
            /* as for the turn box: the render's answer decides the tick */
            delete this._written[`selected:${HUD_KEEP_NAME}`];
            this._control.toggleHudKeep();
            this._render();
        });
        this._bind(PROFILE_NAME, () => {
            /* as for the turn box: patchd's answer decides the tick */
            delete this._written[`selected:${PROFILE_NAME}`];
            this._profiles.setOwn(!this._profiles.own);
            this._render();
        });
        /* The HMI moves the drop-down's choice and the slider itself; the
         * control's state, as asked and then as the render says, decides
         * what they show. */
        if (this._components[MAP_COLOURS_NAME]) {
            this._components[MAP_COLOURS_NAME].on('action', (ev) => this._press(MAP_COLOURS_NAME, () => {
                delete this._written[`cell:${MAP_COLOURS_NAME}:SelectedItem`];
                this._control.setMapColours(MAP_COLOURS[ev && ev.row]);
                this._render();
            }));
        }
        if (this._components[PANEL_RENDERER_NAME]) {
            this._components[PANEL_RENDERER_NAME].on('action', (ev) => this._press(PANEL_RENDERER_NAME, () => {
                delete this._written[`cell:${PANEL_RENDERER_NAME}:SelectedItem`];
                this._control.setPanelRenderer(ID7_PANEL_RENDERERS[ev && ev.row]);
                this._render();
            }));
        }
        if (this._components[AURA_SHIFTED_EDGE_NAME]) {
            this._bind(AURA_SHIFTED_EDGE_NAME, () => {
                delete this._written[`selected:${AURA_SHIFTED_EDGE_NAME}`];
                this._control.toggleAuraShiftedEdge();
                this._render();
            });
        }
        this._components[FULLMAP_LANGUAGE_NAME].on('action', (ev) => this._press(FULLMAP_LANGUAGE_NAME, () => {
            delete this._written[`cell:${FULLMAP_LANGUAGE_NAME}:SelectedItem`];
            const choice = i18n.LANGUAGE_CHOICES[ev && ev.row];
            if (choice) this._control.setFullmapLanguage(choice[0]);
        }));
        this._components[SHOW_ON_NAME].on('action' , (ev) => this._press(SHOW_ON_NAME, () => {
            delete this._written[`cell:${SHOW_ON_NAME}:SelectedItem`];
            this._control.showOn(SHOWN_ON[ev && ev.row]);
            this._render();
        }));
        /* the SDK writes the slider's new step after telling it: the step it
         * shows is written again after that */
        this._components[HUD_SIZE_NAME].on('changed', (step) => {
            if (step !== this._written[`cell:${HUD_SIZE_NAME}:0:Value`]) {
                logger.info(`SLIDER ${HUD_SIZE_NAME} ${step}`);
                delete this._written[`cell:${HUD_SIZE_NAME}:0:Value`];
                this._control.setHudSizeStep(step);
                setImmediate(() => this._render());
            }
        });
        if (this._components[HUD_ZOOM_NAME]) {
            this._components[HUD_ZOOM_NAME].on('action', (ev) => this._press(HUD_ZOOM_NAME, () => {
                delete this._written[`cell:${HUD_ZOOM_NAME}:SelectedItem`];
                this._control.setHudZoom(HUD_ZOOM_LEVELS[ev && ev.row]);
                this._render();
            }));
        }
        Object.keys(HUD_MOVE_NAMES).forEach((dir) => this._bind(HUD_MOVE_NAMES[dir], () => this._control.moveHud(dir)));
        this._bind(HUD_CENTRE_NAME, () => this._control.centreHud());
        /* The cards: a box's tick is patchd's answer, not the press, so it
         * is forgotten here and written again from the answer. Dashboard
         * picks the preset the profile filled in; Adjust card only picks
         * which card the Move buttons act on, and is never sent anywhere. */
        CARD_TOGGLE_NAMES.forEach((name) => {
            this._bind(CARD_ON_NAMES[name], () => {
                delete this._written[`selected:${CARD_ON_NAMES[name]}`];
                const on = this._control.cardOn(name);
                if (on !== null) {
                    this._control.setCardOn(name, !on);
                }
                this._render();
            });
        });
        this._components[CARD_PRESET_NAME].on('action', (ev) => this._press(CARD_PRESET_NAME, () => {
            delete this._written[`cell:${CARD_PRESET_NAME}:SelectedItem`];
            this._control.setCardPreset(CARD_PRESETS[ev && ev.row]);
            this._render();
        }));
        if (this._components[TURN_CARD_SIZE]) {
            this._components[TURN_CARD_SIZE].on('action', (ev) => this._press(TURN_CARD_SIZE, () => {
                delete this._written[`cell:${TURN_CARD_SIZE}:SelectedItem`];
                this._control.setTurnCardSize(TURN_CARD_SIZES[ev && ev.row]);
                this._render();
            }));
        }
        this._components[CARD_WHICH_NAME].on('action', (ev) => this._press(CARD_WHICH_NAME, () => {
            delete this._written[`cell:${CARD_WHICH_NAME}:SelectedItem`];
            let picked = CARD_NAMES[ev && ev.row] || CARD_NAMES[0];
            if (this._control.fullviewMode() === 'stock' && picked === 'speed') {
                picked = 'turn';
            }
            this._cardWhich = picked;
            this._render();
        }));
        Object.keys(CARD_MOVE_NAMES).forEach((dir) =>
            this._bind(CARD_MOVE_NAMES[dir], () => this._control.moveCard(this._cardWhich, dir)));
        this._bind(CARD_RESET_NAME, () => this._control.resetCard(this._cardWhich));
        /* One button per mode, as in the reference settings app. The preview
         * follows the engine's own mode (not the press), so a rejected change
         * never leaves the picture showing the wrong layout. */
        Object.keys(MODE_BUTTONS).forEach((mode) => {
            this._bind(MODE_BUTTONS[mode], () => {
                if (this._control.canChooseFullviewMode()) {
                    this._control.setFullviewMode(mode);
                    this._render();
                }
                return Promise.resolve();
            });
        });
        this._components[MAP_SCALE_NAME].on('action', (ev) => this._press(MAP_SCALE_NAME, () => {
            delete this._written[`cell:${MAP_SCALE_NAME}:SelectedItem`];
            this._control.setMapZoom(MAP_ZOOM_LEVELS[ev && ev.row]);
            this._render();
        }));
        this._bind(CAPTURE_NAME, () => this._control.capture());
        this._bind(LOGS_USB, () => {
            delete this._written[`selected:${LOGS_USB}`];
            this._logs.toggleUsb();
            this._renderLogs();
        });
        this._bind(LOGS_SEND, () => this._logs.sendSupport());
        this._bind(NAV_CARDS_NAME, () => Promise.resolve(rhmi.openState(CARDS_STATE))
            .catch((err) => logger.warn(`openState ${CARDS_STATE} failed: ${err && err.message}`)));
        this._bind(NAV_HUD_NAME, () => Promise.resolve(rhmi.openState(HUD_STATE))
            .catch((err) => logger.warn(`openState ${HUD_STATE} failed: ${err && err.message}`)));
        this._bind(LOGS_NAME, () => Promise.resolve(rhmi.openState(LOGS_STATE))
            .catch((err) => logger.warn(`openState ${LOGS_STATE} failed: ${err && err.message}`)));
        this._bind(NAV_ABOUT_NAME, () => Promise.resolve(rhmi.openState(ABOUT_STATE))
            .catch((err) => logger.warn(`openState ${ABOUT_STATE} failed: ${err && err.message}`)));
        this._bind(LOGS_SAVE, () => this._logs.save());
        // Presses also arrive as the application's raw 'userEvent'; both paths
        // land in _press, which keeps a press delivered twice to one.
        rhmi.on('userEvent', (ev) => {
            const entry = ev && ev.eventType === 'ACTION' && this._actionById[Number(ev.sourceId)];
            if (entry) {
                this._press(entry.name, entry.handler);
            }
        });
        rhmi.on('applicationStackChanged', (stack) => {
            // The app holds the foreground while the stack has a ROOT_APP slot;
            // the empty stack seen during startup is ignored.
            const keys = stack && typeof stack === 'object' ? Object.keys(stack) : [];
            if (!keys.length) {
                return;
            }
            if (Object.prototype.hasOwnProperty.call(stack, 'ROOT_APP')) {
                this._sawForeground = true;
                this._setVisible(true);
            } else if (this._sawForeground) {
                this._setVisible(false);
            }
        });
        rhmi.on('restoreHmi', () => {
            logger.info('RESTORE_HMI: re-pushing page content');
            this._written = {};
            this._qr.value = undefined;
            this._turnPreview.value = undefined;
            this._render();
            this._renderLogs();
        });
        this._state.on('visible', (event) => this._pageVisible('main', isTrue(event && event.visible)));
        this._cardsState.on('visible', (event) => this._pageVisible('cards', isTrue(event && event.visible)));
        this._hudState.on('visible', (event) => this._pageVisible('hud', isTrue(event && event.visible)));
        this._logsState.on('visible', (event) => this._pageVisible('logs', isTrue(event && event.visible)));
        this._aboutState.on('visible', (event) => this._pageVisible('about', isTrue(event && event.visible)));
        this._removeStaleQr();
        return Promise.all([
            this._state.updateResources(),
            this._cardsState.updateResources(),
            this._hudState.updateResources(),
            this._logsState.updateResources(),
            this._aboutState.updateResources()
        ]).then(() => {
            logger.info(`page ready: ${names.length} components found`);
            this._render();
            this._renderLogs();
        });
    }

    /* The words follow the HMI's display language: read at start and on
     * each change; English until then, and without it. Never holds up the
     * start. */
    _setupLanguage() {
        logger.info(`languages: en ${i18n.codes().join(' ')}`);
        const [iface, instance] = HMI_CONTEXT;
        let proxy;
        Promise.resolve()
            .then(() => someipBuilders.buildTypedProxy(iface, instance))
            .then((p) => { proxy = p; return proxy.init(); })
            .then(() => proxy.waitUntilAvailable())
            .then(() => proxy.currentDisplayLanguage.subscribe((v) => this._displayLanguage(v)))
            .then(() => proxy.currentDisplayLanguage.getValue())
            .then((v) => this._displayLanguage(v))
            .catch((err) => logger.warn(`display language unavailable from ${iface}: ${err && err.message}`));
    }

    _displayLanguage(value) {
        const changed = i18n.setHmiLanguage(value);
        this._control.setFullmapHmiLanguage(i18n.cardDisplayLanguage());
        if (changed) {
            logger.info(`display language ${value}: ${i18n.language()}`);
            this._render();
            this._renderLogs();
        }
    }

    _bind(name, handler) {
        const comp = this._components[name];
        if (!comp) {
            logger.warn(`BIND SKIPPED (missing component): ${name}`);
            return;
        }
        let id = null;
        try {
            id = comp.getId();
        } catch (e) {
            id = null;
        }
        if (id !== null) {
            this._actionById[Number(id)] = { name, handler };
        }
        logger.info(`BIND OK: ${name} (id ${id})`);
        comp.on('action', () => this._press(name, handler));
    }

    _press(name, handler) {
        const now = Date.now();
        if (now - (this._lastPress[name] || 0) < PRESS_DEDUPE_MS) {
            return;
        }
        this._lastPress[name] = now;
        logger.info(`BUTTON ACTION ${name}`);
        try {
            handler();
        } catch (err) {
            logger.warn(`${name} failed: ${err && err.message}`);
        }
    }

    /* The app manager inserts the public tile from application.json, with its
     * name and icon from the manager's own bundles, and hands it to the app at
     * start; the SDK emits 'entryPointExecute' on a tap. The app leaves the
     * name and icon alone: its own bundles end with its process, and a tile
     * pointing at them shows no name once the manager stops the app. */
    _registerEntryPoints() {
        const descriptions = (this.appDescription &&
            this.appDescription.application.entryPoints) || [];
        const ours = this.getEntryPoints().find(
            (ep) => descriptions.some((d) => d.uuid === ep.getDescription().uuid));
        if (!ours) {
            return Promise.reject(new Error('no entry point handed over by the manager'));
        }
        const description = ours.getDescription();
        return ours.init()
            .then(() => this.rhmiApplication.mapEntryState(description.uuid, this._state))
            .then(() => ours.setAvailability('ENABLED'))
            .then(() => logger.info(`entry point ${description.name} ENABLED`));
    }

    _onEntryPointExecute(uuid) {
        if (this._shutdownPromise || !this.rhmiApplication || !uuid) {
            return Promise.resolve();
        }
        this._sawForeground = true;
        /* the tile opens the main page, whichever page the app was left on;
         * its stack change may have come first and opened the Logs page's socket */
        this._shownPage = 'main';
        this._pages.logs = false;
        this._logs.close();
        this._setVisible(true);
        return Promise.resolve(this.rhmiApplication.openEntryState(uuid))
            .catch((err) => logger.warn(`openEntryState failed: ${err && err.message}`));
    }

    /* ---- visibility ---- */
    /* One page shown or hidden. The logs socket follows the Logs page; the
     * app counts as hidden once neither page has shown for HIDE_SETTLE_MS. */
    _pageVisible(page, visible) {
        if (this._shutdownPromise) {
            return;
        }
        this._pages[page] = visible;
        if (visible) {
            this._shownPage = page;
        }
        if (page === 'logs') {
            if (visible) {
                this._logs.open();
            } else {
                this._logs.close();
            }
        }
        clearTimeout(this._hideTimer);
        this._hideTimer = null;
        if (visible) {
            this._sawForeground = true;
            this._setVisible(true);
        } else if (!Object.values(this._pages).some(Boolean)) {
            this._hideTimer = setTimeout(() => {
                this._hideTimer = null;
                this._setVisible(false);
            }, HIDE_SETTLE_MS);
        }
        if (page === 'cards')
            this._renderTurnCardPreview();
    }

    _setVisible(visible) {
        if (!visible) {
            this._pages = { main: false, cards: false, hud: false, logs: false, about: false };
            this._logs.close();
        }
        if (this._shutdownPromise || this._visible === visible) {
            return;
        }
        this._visible = visible;
        logger.info(`page ${visible ? 'visible' : 'hidden'}`);
        this._reportVisibilityStatus(visible);
        if (visible) {
            this._control.open();
            this._profiles.refresh();
            /* back from an overlay or another app on the Logs page, which
             * says nothing of its own */
            if (this._shownPage === 'logs') {
                this._pages.logs = true;
                this._logs.open();
            }
        } else {
            this._control.close();
        }
    }

    _reportVisibilityStatus(visible) {
        if (!this._initialized || !this._appStatusService) {
            return;
        }
        const reports = visible ?
            [this.registerActive(), this.registerHmiVisible()] :
            [this.unregisterHmiVisible(), this.registerInactive()];
        reports.forEach((report) => Promise.resolve(report).catch((err) =>
            logger.warn(`app status report failed: ${err && err.message}`)));
    }

    /* ---- rendering ---- */
    /* Writes text into a component's row unless it already shows it. */
    _write(name, text) {
        if (this._written[name] !== text) {
            this._written[name] = text;
            Promise.resolve(this._components[name].setValue(0, 'Text', text, 'Text'))
                .catch((err) => logger.warn(`${name} render failed: ${err && err.message}`));
        }
    }

    /* Writes a cell unless it already holds that value: a cell of the
     * component's (row null) or of its row. The slider's value goes through
     * the slider's own setStepValue, which keeps its step in step with it. */
    _writeCell(name, cell, value, type, row) {
        const key = `cell:${name}:${row == null ? '' : `${row}:`}${cell}`;
        if (this._written[key] !== value) {
            this._written[key] = value;
            const comp = this._components[name];
            Promise.resolve(cell === 'Value' && comp.setStepValue ? comp.setStepValue(value)
                : row == null ? comp.setValue(cell, value, type) : comp.setValue(row, cell, value, type))
                .catch((err) => logger.warn(`${name} ${cell} failed: ${err && err.message}`));
        }
    }

    /* A drop-down: its header, its items and the choice at `index`, '—' in
     * place of the first item while there is none (index < 0). */
    _writeDropDown(name, header, items, index) {
        this._writeCell(name, 'HeaderText', header, 'Text');
        items.forEach((text, row) => this._writeCell(name, 'ItemText', row === 0 && index < 0 ? '\u2014' : text, 'Text', row));
        this._writeCell(name, 'SelectedItem', Math.max(index, 0), 'UInt');
    }

    /* Enables a component unless it already holds that state (the
     * drop-down and the slider have no setEnabled, only the property). */
    _setEnabled(name, enabled) {
        const key = `enabled:${name}`;
        if (this._written[key] !== enabled) {
            this._written[key] = enabled;
            const comp = this._components[name];
            Promise.resolve(comp.setEnabled ? comp.setEnabled(enabled) : comp.setProperty('Enabled', enabled ? 1 : 0, 'UInt'))
                .catch((err) => logger.warn(`${name} enable failed: ${err && err.message}`));
        }
    }

    /* Shows or hides a component unless it already holds that state. */
    _setVisibleComp(name, visible) {
        const key = `visible:${name}`;
        if (this._written[key] !== visible) {
            this._written[key] = visible;
            const comp = this._components[name];
            Promise.resolve(comp.setVisible ? comp.setVisible(visible) : comp.setProperty('Visible', visible ? 1 : 0, 'UInt'))
                .catch((err) => logger.warn(`${name} visibility failed: ${err && err.message}`));
        }
    }

    /* Ticks or unticks a checkbox unless it already holds that state. */
    _setSelected(name, selected) {
        const key = `selected:${name}`;
        if (this._written[key] !== selected) {
            this._written[key] = selected;
            Promise.resolve(this._components[name].setValue(0, 'eParam_RowSelected', selected, 'Bool'))
                .catch((err) => logger.warn(`${name} select failed: ${err && err.message}`));
        }
    }

    _render() {
        if (!this._state || this._shutdownPromise) {
            return;
        }
        const c = this._control;
        const about = t('About');
        this._write(NAV_ABOUT_NAME, about);
        this._write(ABOUT_TITLE_NAME, about);
        const version = this._packageJson && this._packageJson.version;
        this._write(ABOUT_VERSION_NAME, version ? `FULLMAP v${version}` : 'FULLMAP');
        [[HEAD_GENERAL_NAME, t('Projection')], [NAV_CARDS_NAME, t('Widgets')], [NAV_HUD_NAME, t('HUD')],
            [CARDS_TITLE_NAME, t('Widgets')], [HUD_TITLE_NAME, t('HUD')],
            [HEAD_CARPLAY_NAME, t('System status')],
            [LOGS_NAME, t('Logs')], [HEAD_HUD_NAME, t('HUD')],
            [HUD_MOVE_NAMES.left, t('Move left')], [HUD_MOVE_NAMES.right, t('Move right')], [HUD_MOVE_NAMES.up, t('Move up')],
            [HUD_MOVE_NAMES.down, t('Move down')], [HUD_CENTRE_NAME, t('Centre')],
            [CARD_MOVE_NAMES.left, t('Move left')], [CARD_MOVE_NAMES.right, t('Move right')],
            [CARD_MOVE_NAMES.up, t('Move up')], [CARD_MOVE_NAMES.down, t('Move down')],
            [CARD_RESET_NAME, t('Reset card')],
            [RESTART_NAME, t('Restart head unit')]].forEach(([name, text]) => this._write(name, text));
        this._write(STATUS_NAME, c.statusText());
        this._write(CLUSTER_STATUS_NAME, c.mapText());
        this._setVisibleComp(CAPTURE_NAME, false);
        this._setVisibleComp(CAPTURE_STATUS, false);
        [[RESTART_NAME, c.canRestart()]]
            .forEach(([name, enabled]) => this._setEnabled(name, enabled));
        const restartText = c.restartText();
        this._setVisibleComp(RESTART_NAME, c.restartNeeded() || c.restartRequested());
        this._write(RESTART_STATUS_NAME, restartText);
        this._setVisibleComp(RESTART_STATUS_NAME, restartText !== '');
        const wifi = c.wifiText(), hint = c.wifiHint();
        this._write(WIFI_NAME, wifi);
        this._setVisibleComp(WIFI_NAME, wifi !== '');
        this._write(WIFI_HINT_NAME, hint);
        this._setVisibleComp(WIFI_HINT_NAME, hint !== '');
        const hide = c.hideGuidance();
        const unavailable = c.guidanceUnavailable();
        const shownOn = c.shownOn();
        this._writeDropDown(SHOW_ON_NAME, t('Show on'), [t('Map mode'), t('HUD mode'), t('Map mode') + ' + HUD', t('Off')],
            SHOWN_ON.indexOf(shownOn));
        this._setEnabled(SHOW_ON_NAME, c.canChooseShownOn());
        if (this._components[MAP_COLOURS_NAME]) {
            this._writeDropDown(MAP_COLOURS_NAME, t('Cluster map colours'), [t('Auto'), t('Light'), t('Dark')],
                MAP_COLOURS.indexOf(c.mapColours()));
            this._setEnabled(MAP_COLOURS_NAME, c.canSetMapColours());
        }
        const languageMode = c.renderStatus && c.renderStatus.fullmap_language;
        this._writeDropDown(FULLMAP_LANGUAGE_NAME, t('FULLMAP language'),
            [t('As in iDrive')].concat(i18n.LANGUAGE_CHOICES.slice(1).map((choice) => choice[1])),
            i18n.LANGUAGE_CHOICES.findIndex((choice) => choice[0] === languageMode));
        this._setEnabled(FULLMAP_LANGUAGE_NAME, c.render.link === 'up' && c.canEditDriverSettings());
        const overspeed = c.overspeedAlert();
        this._write(OVERSPEED_ALERT_NAME, t('Overspeed glow'));
        this._setSelected(OVERSPEED_ALERT_NAME, overspeed === true);
        this._setEnabled(OVERSPEED_ALERT_NAME, overspeed !== null && c.render.link === 'up' && c.canEditDriverSettings());
        const profiles = this._profiles;
        this._write(PROFILE_NAME, t('Own settings for this driver'));
        this._setSelected(PROFILE_NAME, profiles.ownShown());
        this._setEnabled(PROFILE_NAME, profiles.canChooseOwn());
        /* the turn box's hold follows the map on the cluster */
        this._setEnabled(GUIDE_NAME, hide !== null && !unavailable && c.clusterOn() !== false && c.canEditDriverSettings());
        this._write(GUIDE_NAME, t("Hide BMW's turn box"));
        this._setSelected(GUIDE_NAME, !!hide && !unavailable);
        this._write(HUD_NAME, c.hudText());
        this._write(HUD_KEEP_NAME, t("Keep HUD map over BMW's pop-ups"));
        this._setSelected(HUD_KEEP_NAME, c.hudKeepShown() === true);
        this._setEnabled(HUD_KEEP_NAME, c.canKeepHud());
        /* the size slider and the place buttons: greyed while the HUD is off
         * or disabled (the HMI greys no label) */
        const adjust = c.canChangeHudSize();
        this._setEnabled(NAV_HUD_NAME, adjust || c.canKeepHud());
        this._writeCell(HUD_SIZE_NAME, 'TextDescription', c.hudSizeText(), 'Text', 0);
        if (c.hudSizeStep() !== null) {
            this._writeCell(HUD_SIZE_NAME, 'Value', c.hudSizeStep(), 'SInt', 0);
        }
        this._setEnabled(HUD_SIZE_NAME, adjust);
        const zoom = c.hudZoom();
        if (this._components[HUD_ZOOM_NAME]) {
            this._writeDropDown(HUD_ZOOM_NAME, t('Map zoom'), HUD_ZOOM_LEVELS.map((pct) => t('{0} %', pct)),
                HUD_ZOOM_LEVELS.indexOf(zoom));
            this._setVisibleComp(HUD_ZOOM_NAME, zoom !== null);
            this._setEnabled(HUD_ZOOM_NAME, adjust && zoom !== null);
        }
        this._write(HUD_POS_NAME, c.hudPositionText());
        Object.values(HUD_MOVE_NAMES).forEach((n) => this._setEnabled(n, adjust));
        this._setEnabled(HUD_CENTRE_NAME, c.canCentreHud());
        /* the full view: explicit mode buttons and the engine's word
         * on the car; the buttons greyed until the render reports a mode */
        this._write(HEAD_FULLVIEW_NAME, t('View & settings'));
        const mapMode = c.clusterOn() === true;
        const panelRenderer = c.panelRenderer();
        if (this._components[PANEL_RENDERER_NAME]) {
            const labels = [t('Normal'), t('Option 2: previous shaders'), t('Option 3: no bitmap mask')];
            const items = labels.map((label, index) => {
                const result = c.panelRendererResult(ID7_PANEL_RENDERERS[index]);
                return result ? label + ' · ' + result : label;
            });
            this._writeDropDown(PANEL_RENDERER_NAME, t('Fullscreen renderer'), items, ID7_PANEL_RENDERERS.indexOf(panelRenderer));
            this._setVisibleComp(PANEL_RENDERER_NAME, panelRenderer !== null);
            this._setEnabled(PANEL_RENDERER_NAME, c.canSetPanelRenderer());
        }
        if (this._components[AURA_SHIFTED_EDGE_NAME]) {
            const shifted = c.auraShiftedEdge();
            this._write(AURA_SHIFTED_EDGE_NAME, t('Test soft edge for shifted map'));
            this._setVisibleComp(AURA_SHIFTED_EDGE_NAME, shifted !== null);
            this._setSelected(AURA_SHIFTED_EDGE_NAME, shifted === true);
            this._setEnabled(AURA_SHIFTED_EDGE_NAME, c.canSetAuraShiftedEdge());
        }
        if (this._components[PANEL_RENDERER_HINT]) {
            const rendererHint = c.panelRendererHint();
            this._write(PANEL_RENDERER_HINT, rendererHint);
            this._setVisibleComp(PANEL_RENDERER_HINT, rendererHint !== '');
        }
        const limitShade = c.speedLimitShade();
        this._write(SPEED_LIMIT_SHADE_NAME, t('Dim map behind speed limit sign'));
        this._setVisibleComp(SPEED_LIMIT_SHADE_NAME, limitShade !== null);
        this._setSelected(SPEED_LIMIT_SHADE_NAME, limitShade === true);
        this._setEnabled(SPEED_LIMIT_SHADE_NAME, c.canSetSpeedLimitShade());
        const selectedMode = c.fullviewMode();
        Object.keys(MODE_BUTTONS).forEach((mode) => {
            const name = MODE_BUTTONS[mode];
            const pending = mode === selectedMode && c.fullviewPending();
            if (mode === 'panel-extended') {
                this._setVisibleComp(name, !c.usesParametricPanelRenderer());
            }
            this._write(name, t(MODE_WORDS[mode]) + (pending ? ` ${t('(after restart)')}` : ''));
            this._setEnabled(name, c.canChooseFullviewMode(mode) && mapMode && mode !== selectedMode);
        });
        this._write(FULLSCREEN_RETRY_NAME, c.fullscreenRetryText());
        this._setVisibleComp(FULLSCREEN_RETRY_NAME, c.fullscreenRetryState() !== 'off');
        this._setEnabled(FULLSCREEN_RETRY_NAME, c.canRetryFullscreen());
        const retryHint = c.fullscreenRetryHint();
        this._write(FULLSCREEN_RETRY_HINT, retryHint);
        this._setVisibleComp(FULLSCREEN_RETRY_HINT, retryHint !== '');
        const scale = c.mapZoom();
        const showScale = mapMode && scale !== null;
        const selectedScale = Math.max(0, Math.min(MAP_ZOOM_LEVELS.length - 1, Math.round((scale - 100) / 20)));
        this._writeDropDown(MAP_SCALE_NAME, t('Size: {0}', t('{0} %', scale || 100)),
            MAP_ZOOM_LEVELS.map((pct) => t('{0} %', pct)), selectedScale);
        this._setVisibleComp(MAP_SCALE_NAME, showScale);
        this._setEnabled(MAP_SCALE_NAME, showScale && c.canChangeFullview());
        /* the app's own version, next to the car the engine resolved */
        this._write(FULLVIEW_CAR_NAME, version ? `${c.fullviewStatusText()} \u00b7 v${version}` : c.fullviewStatusText());
        /* the cards: which are drawn, the preset the profile filled in, and
         * where the one the Move buttons act on sits. A card the profile
         * never built has no place to move and no switch to throw, so its
         * box and the buttons are greyed rather than lying. */
        this._write(HEAD_CARDS_NAME, t('Widgets'));
        const cards = c.canChangeCards();
        this._setEnabled(NAV_CARDS_NAME, cards);
        const isStock = c.fullviewMode() === 'stock';
        if (isStock && this._cardWhich === 'speed') {
            this._cardWhich = 'turn';
        }
        CARD_TOGGLE_NAMES.forEach((name) => {
            const box = CARD_ON_NAMES[name];
            this._write(box, t(CARD_NAME_WORDS[name]));
            this._setSelected(box, c.cardOn(name) === true);
            this._setEnabled(box, cards && !(isStock && name === 'speed') && c.cardOn(name) !== null);
        });
        const turnCardSize = c.turnCardSize();
        if (this._components[TURN_CARD_SIZE]) {
            this._writeDropDown(TURN_CARD_SIZE, t('Turn card size'),
                TURN_CARD_SIZES.map((pct) => `${pct} %`), TURN_CARD_SIZES.indexOf(turnCardSize));
            this._setVisibleComp(TURN_CARD_SIZE, turnCardSize !== null);
            this._setEnabled(TURN_CARD_SIZE, c.canSetTurnCardSize());
        }
        this._renderTurnCardPreview();
        this._writeDropDown(CARD_PRESET_NAME, t('Dashboard'),
            CARD_PRESETS.map((name) => t(CARD_PRESET_WORDS[name])), CARD_PRESETS.indexOf(c.cardPreset()));
        this._setEnabled(CARD_PRESET_NAME, cards && CARD_PRESETS.indexOf(c.cardPreset()) >= 0);
        this._writeDropDown(CARD_WHICH_NAME, t('Adjust card'),
            CARD_NAMES.map((name) => t(CARD_NAME_WORDS[name])), Math.max(CARD_NAMES.indexOf(this._cardWhich), 0));
        this._setEnabled(CARD_WHICH_NAME, cards);
        this._write(CARD_AT_NAME, c.cardAtText());
        const at = c.cardOffset(this._cardWhich);
        Object.values(CARD_MOVE_NAMES).forEach((n) => this._setEnabled(n, cards && !!at));
        this._setEnabled(CARD_RESET_NAME, c.canResetCard(this._cardWhich));
    }

    _renderLogs() {
        if (!this._logsState || this._shutdownPromise) {
            return;
        }
        this._write(LOGS_SAVE, t('Save logs'));
        const usb = this._logs.usbEnabled();
        this._write(LOGS_USB, t('Logs to USB'));
        this._setEnabled(LOGS_USB, usb !== null);
        this._setSelected(LOGS_USB, usb === true);
        const supportHost = this._logs.supportHost();
        const supportStatus = this._logs.supportStatusText();
        this._write(LOGS_SEND, t('Send logs to developer'));
        this._write(LOGS_SEND_INFO, t('Sends VIN and logs to {0}', supportHost));
        this._write(LOGS_SEND_STATUS, supportStatus);
        this._setVisibleComp(LOGS_SEND, !!supportHost);
        this._setVisibleComp(LOGS_SEND_INFO, !!supportHost);
        this._setVisibleComp(LOGS_SEND_STATUS, !!supportHost && !!supportStatus);
        this._setEnabled(LOGS_SEND, this._logs.canSendSupport());
        this._write(LOGS_STATUS, this._logs.statusText());
        const url = this._logs.url();
        this._write(LOGS_URL, this._logs.urlText());
        this._setEnabled(LOGS_SAVE, this._logs.canSave());
        const rows = this._logs.rows();
        LOGS_ROW_NAMES.forEach((name, i) => {
            const text = oneRow(rows[i]);
            this._write(name, text);
            this._setVisibleComp(name, text !== '');
        });
        this._setVisibleComp(LOGS_QR, !!url);
        if (url) {
            this._showQr(url);
        }
    }

    _renderTurnCardPreview() {
        if (!this._components[TURN_CARD_PREVIEW] || !this._components[TURN_CARD_PREVIEW_LABEL])
            return;
        const pct = this._control.turnCardSize();
        const visible = this._visible && this._shownPage === 'cards' && this._pages.cards && pct !== null;
        this._write(TURN_CARD_PREVIEW_LABEL, t('Turn card preview (sample)'));
        this._setVisibleComp(TURN_CARD_PREVIEW_LABEL, visible);
        this._setVisibleComp(TURN_CARD_PREVIEW, visible);
        if (visible)
            this._showGraphic(this._turnPreview, TURN_CARD_PREVIEW, 'turn', pct, () => turnCardPreview(pct));
    }

    _showQr(url) {
        return this._showGraphic(this._qr, LOGS_QR, 'qr', url, () => qrPng(url).png);
    }

    /* Replace an RHMI image, then retire its previous file and handle. */
    _showGraphic(state, component, prefix, value, makePng) {
        const rhmi = this.rhmiApplication;
        if (state.value === value || !rhmi) {
            return state.chain;
        }
        state.value = value;
        state.chain = state.chain.then(() => {
            if (this._shutdownPromise)
                return;
            /* the HMI reads the picture: the folder and the file world-readable */
            try {
                fs.mkdirSync(QR_DIR);
            } catch (e) {
                if (e.code !== 'EEXIST') {
                    throw e;
                }
            }
            fs.chmodSync(QR_DIR, 0o755);
            const file = path.join(QR_DIR, `${prefix}_${process.pid}_${++nextGraphicFile}.png`);
            const bundle = rhmi.getResourceBundle();
            const old = state.file;
            let createdFile = false;
            return Promise.resolve().then(() => {
                const png = makePng();
                const fd = fs.openSync(file, 'wx', 0o644);
                createdFile = true;
                try {
                    fs.writeFileSync(fd, png);
                    fs.fchmodSync(fd, 0o644);
                } finally {
                    fs.closeSync(fd);
                }
                return bundle.createResourceHandles([file]);
            })
                .then(() => this._components[component].setValue(0, 'Graphic', file, 'ResourceId'))
                .then(() => rhmi.flush())
                .then(() => {
                    state.file = file;
                    return old ? this._retireQr(bundle, old) : undefined;
                })
                .catch((err) => {
                    if (!createdFile) throw err;
                    return this._retireQr(bundle, file).then(() => { throw err; });
                });
        }).catch((err) => {
            if (state.value === value)
                state.value = undefined;
            logger.warn(`${component} image failed: ${err && err.message}`);
        });
        return state.chain;
    }

    _retireQr(bundle, file) {
        return Promise.resolve()
            .then(() => bundle.destroyResourceHandles([file]))
            .catch((err) => logger.warn(`QR handle ${file}: ${err && err.message}`))
            .then(() => {
                try {
                    fs.unlinkSync(file);
                } catch (e) {
                    /* gone already */
                }
            });
    }

    _removeStaleQr() {
        try {
            fs.readdirSync(QR_DIR).filter((n) => /^(?:qr|turn)_\d+(?:_\d+)?\.png$/.test(n))
                .forEach((n) => fs.unlinkSync(path.join(QR_DIR, n)));
        } catch (e) {
            /* no folder yet */
        }
    }

    /* ---- shutdown ---- */
    _handleShutdown(reason) {
        if (this._shutdownPromise) {
            return this._shutdownPromise;
        }
        logger.info(`atlanteg_fullmap shutdown: ${JSON.stringify(reason)}`);
        clearTimeout(this._hideTimer);
        if (this._speed) this._speed.stop();
        this._control.close();
        this._logs.shutdown();
        this._profiles.stop();
        this._shutdownPromise = Promise.all([this._qr.chain, this._turnPreview.chain])
            .then(() => {
                [this._qr.file, this._turnPreview.file].filter(Boolean).forEach((file) => {
                    try {
                        fs.unlinkSync(file);
                    } catch (e) {
                        /* gone already */
                    }
                });
            })
            .then(() => this.destroyBundles().catch((err) =>
                logger.info(`destroyBundles: ${err && err.message}`)))
            .then(() => process.exit(0));
        return this._shutdownPromise;
    }
}

const app = new WazeClusterApp();
app.start().catch((err) => {
    /* Stays resident so the manager can stop or restart it. */
    logger.error(`atlanteg_fullmap failed to start: ${err && err.message}`);
});
