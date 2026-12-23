// SPDX-License-Identifier: GPL-3.0-or-later
'use strict';

const OnlineApp = require('oap-sdk/src/core/OnlineApp.js');
const logger = require('oap-sdk/src/logging/logging').getSDKLogger();
const STATE_NAME = 'ST_OnlineApps_Telebimmer';

class Telebimmer extends OnlineApp {
    constructor() {
        super();
        this.on('initialized', () => this.setup().catch((err) => logger.error(err.message)));
        this.on('entryPointExecute', (uuid) => this.open(uuid).catch((err) => logger.warn(err.message)));
        this.on('changeVisibility', (data) => {
            if (data && data.visible === false) this.reportVisibility(false);
        });
        this.on('error', (err) => logger.warn(err.message));
        this.on('shutdown', () => {
            Promise.resolve().then(() => this.destroyBundles())
                .catch((err) => logger.warn(err.message))
                .then(() => process.exit(0));
        });
    }

    async setup() {
        const rhmi = this.rhmiApplication;
        if (!rhmi) {
            await this.initialized();
            return;
        }
        const page = rhmi.getByName(STATE_NAME);
        const description = this.appDescription.application.entryPoints[0];
        const entry = this.getEntryPoints().find((item) => item.getDescription().uuid === description.uuid);
        if (!page || !entry) {
            throw new Error('Telebimmer: missing page or entry point');
        }
        await page.updateResources();
        await entry.init();
        await rhmi.mapEntryState(description.uuid, page);
        page.on('visible', (event) => {
            const visible = event && event.visible;
            this.reportVisibility(visible === true || visible === 1 || visible === '1' || visible === 'true');
        });
        this.entryUuid = description.uuid;
        await entry.setAvailability('ENABLED');
        await this.initialized();
        const last = this.getLastExecutedEntryPointUuid && this.getLastExecutedEntryPointUuid();
        await this.open(last);
    }

    async open(uuid) {
        if (uuid && uuid === this.entryUuid && this.rhmiApplication) {
            this.reportVisibility(true);
            try {
                await this.rhmiApplication.openEntryState(uuid);
            } catch (err) {
                if (!/INVALID_UUID/.test(String(err && err.message))) throw err;
                await this.rhmiApplication.openState(STATE_NAME);
            }
        }
    }

    reportVisibility(visible) {
        if (!this._initialized || !this._appStatusService || visible === this.visible) return;
        this.visible = visible;
        const methods = visible ? ['registerActive', 'registerHmiVisible'] :
            ['unregisterHmiVisible', 'registerInactive'];
        methods.forEach((method) => Promise.resolve().then(() => this[method]())
            .catch((err) => logger.warn(err.message)));
    }
}

const app = new Telebimmer();
app.start().catch((err) => logger.error(err.message));
