// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Robert Nisipeanu
'use strict';
/**
 * The app's words in the head unit's display language. The English text is
 * the key: t('Status: {0}', t('Patched')) is its translation in the
 * language in use, with {0}, {1} ... replaced by the arguments, or the
 * English where the language has no translation. Arguments that come from
 * the tools (reasons, addresses, numbers, file names) are data and are
 * never translated.
 *
 * The languages are src/locales.js (tools/gen_locales.js, from
 * locales/<code>.json). setHmiLanguage(value) picks the one for the HMI's
 * display language (a CommonTypes.Language name), English for any other,
 * an invalid value or none.
 */
const LOCALES = require('./locales.js');

const LANGUAGE_CHOICES = [
    ['auto', null], ['ru', 'Русский'], ['en', 'English'], ['mk', 'Македонски'],
    ['sr', 'Српски'], ['de', 'Deutsch'], ['he', 'עברית'], ['ar', 'العربية'],
    ['fr', 'Français'], ['zh-CN', '简体中文'], ['hi', 'हिन्दी'], ['es', 'Español'],
    ['pt', 'Português'], ['ja', '日本語'], ['tr', 'Türkçe']
];
const NATIVE_LANGUAGES = new Set(LANGUAGE_CHOICES.slice(1).map(([code]) => code)
    .concat('fr-CA', 'zh-TW', 'es-US', 'pt-BR'));
let display = null;
let selected = 'auto';

function effectiveLocale() {
    return selected === 'auto' ? display : LOCALES.find((locale) => locale.code === selected) || null;
}

function codes() {
    return LOCALES.map((l) => l.code);
}

/* Returns whether the language changed. */
function setHmiLanguage(value) {
    const previous = effectiveLocale();
    display = LOCALES.find((l) => typeof value === 'string' && l.hmiLanguages.indexOf(value) >= 0) || null;
    return previous !== effectiveLocale();
}

function setLanguageMode(mode) {
    if (!isLanguageMode(mode)) return false;
    const previous = effectiveLocale();
    selected = mode;
    return previous !== effectiveLocale();
}

function isLanguageMode(mode) {
    return LANGUAGE_CHOICES.some(([code]) => code === mode);
}

function cardDisplayLanguage() {
    return display && NATIVE_LANGUAGES.has(display.code) ? display.code : 'en';
}

function language() {
    const current = effectiveLocale();
    return current ? current.code : 'en';
}

function t(key, ...args) {
    const current = effectiveLocale();
    const words = current && current.words;
    const text = words && Object.prototype.hasOwnProperty.call(words, key) && typeof words[key] === 'string' ? words[key] : key;
    return text.replace(/\{(\d+)\}/g, (match, i) => (Number(i) < args.length ? String(args[i]) : match));
}

module.exports = { LANGUAGE_CHOICES, NATIVE_LANGUAGES, isLanguageMode, codes, setHmiLanguage,
    setLanguageMode, cardDisplayLanguage, language, t };
