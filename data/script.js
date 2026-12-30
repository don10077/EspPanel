/* script.js — экран «Панель» (настенная панель ESP32-4848S040C).
 *
 * Шапка, аптайм, сервисы, тема, журнал, служебные экраны и общие разделы
 * настроек (Wi-Fi, MQTT, NTP, FTP, Доступ, Система) — в nw-core.js библиотеки.
 * Здесь только своё: чтение и запись panel.json и раздел настроек «Home
 * Assistant». Всё, что на экранах панели, настраивает вкладка «Экраны»
 * (screens.js) через window.PanelApp (cfg/save/callImport/…).
 *
 * Старые «Комнаты» и «Шапка» (rooms/header) панель нигде не показывала, а
 * их сущности занимали слоты кэша HA: при сохранении они очищаются.
 *
 * Конфигурация панели хранится в /panel.json и целиком читается и пишется
 * через GET/POST /api/panel (JSON). Токен HA наружу не отдаётся: прибор
 * сообщает только tokenSet, а пустое поле токена при сохранении означает
 * «оставить прежний».
 *
 * Пишем на ES5 без стрелок и шаблонных строк: страница должна работать в
 * Samsung Internet на SM-T285 (Chromium ~87) и в Chrome 106.
 */
(function () {
    'use strict';

    var API = { panel: '/api/panel', list: '/api/panel/list' };
    var MAX_VAC_ROOMS = 7;   // сетка на экране 4×2: 7 комнат + «Все»
    var MAX_ENTITIES = 96;     // как HaCache::MAX в прошивке
    var MAX_ID_LEN = 63;       // как EntityState::id[64] в прошивке

    var cfg = null;            // конфигурация panel.json (см. docs/panel-json.md)
    var loading = false;

    function $(id) { return document.getElementById(id); }
    function esc(s) { return NW.esc(s); }
    function fail(e) { NW.toast('Ошибка: ' + (e && e.message ? e.message : e)); }

    function getJson(url) {
        return fetch(url, { cache: 'no-store' }).then(function (r) {
            if (!r.ok) throw new Error('ошибка ' + r.status);
            return r.json();
        });
    }

    /* Любое изменение в редакторе помечает раздел «не сохранено»: библиотека
       следит за событиями input в разделах, а кнопки их не порождают. */
    function touch(secId) {
        var sec = secId ? $(secId) : null;
        if (!sec) return;
        try { sec.dispatchEvent(new Event('input', { bubbles: true })); } catch (e) { /* старый браузер */ }
    }

    /* ================================================================
       ЗАГРУЗКА И СОХРАНЕНИЕ КОНФИГУРАЦИИ
       ================================================================ */

    function loadCfg() {
        if (loading) return;
        loading = true;
        getJson(API.panel).then(function (d) {
            d.ha = d.ha || {};
            d.header = d.header || [];
            d.rooms = d.rooms || [];
            d.status = d.status || {};
            d.tiles = d.tiles || [];
            d.startTile = d.startTile || 0;
            d.heating = d.heating || {};
            d.heating.zones = d.heating.zones || [];
            d.safety = d.safety || {};
            d.safety.zones = d.safety.zones || [];
            d.safety.valves = d.safety.valves || [];
            d.vacuum = d.vacuum || {};
            d.vacuum.rooms = d.vacuum.rooms || [];
            cfg = d;
            fillHa();
            fillName();
        }).catch(function () { /* до входа в систему вернётся 401 — повторим по состоянию */ })
          .then(function () { loading = false; });
    }

    function cleanDevs(list) {
        return list.map(function (d) {
            return { entity: String(d.entity || '').trim(), name: String(d.name || '').trim() };
        }).filter(function (d) { return d.entity; });
    }

    /* Все сущности конфигурации (для проверки и подсчёта занятых слотов кэша прошивки) */
    function collectEntities(b) {
        var out = [];
        function add(e) { if (e) out.push(e); }
        function addList(list, keys) {
            (list || []).forEach(function (x) { keys.forEach(function (k) { add(x[k]); }); });
        }
        add(b.status.outdoor); add(b.status.boiler);
        addList(b.status.leaks, ['entity']);
        b.tiles.forEach(function (t) { add(t.climate); addList(t.quick, ['entity']); });
        add(b.heating.mode);
        addList(b.heating.zones, ['entity', 'toggle']);
        addList(b.safety.zones, ['entity', 'toggle']);
        addList(b.safety.valves, ['entity']);
        ['reset', 'coLevel', 'coStatus', 'gasLevel', 'gasAlarm'].forEach(function (k) { add(b.safety[k]); });
        var v = b.vacuum || { rooms: [] };
        add(v.entity);
        add(v.battery);
        add(v.status);
        add(v.cleanTime);
        add(v.cleanArea);
        add(v.currentRoom);
        addList(v.rooms, ['button', 'script']);
        return out;
    }

    function trimStr(v) { return String(v || '').trim(); }
    function cleanQuick(list) {
        return (list || []).filter(function (q) { return q; }).map(function (q) {
            var o = { entity: trimStr(q.entity), name: trimStr(q.name), icon: trimStr(q.icon) };
            if (q.action && /^vacuum\./.test(o.entity)) o.action = q.action;   // домой / пауза
            return o;
        }).filter(function (q) { return q.entity; });
    }
    function cleanZones(list) {
        return (list || []).map(function (z) {
            return { name: trimStr(z.name), entity: trimStr(z.entity), toggle: trimStr(z.toggle) };
        }).filter(function (z) { return z.entity; });
    }

    /* Собирает тело POST /api/panel из всей конфигурации: страница сохраняет её целиком,
       иначе блоки, которых нет в редакторе, пропадали бы при каждом сохранении. */
    function buildBody() {
        collectHa();
        var b = JSON.parse(JSON.stringify(cfg));
        b.ha = { host: cfg.ha.host, port: cfg.ha.port, token: cfg.ha.newToken || '' };
        b.header = [];   // не показывались на панели, а слоты кэша HA занимали
        b.rooms = [];
        b.status.outdoor = trimStr(b.status.outdoor);
        b.status.boiler = trimStr(b.status.boiler);
        b.tiles = b.tiles.map(function (t) {
            return { name: trimStr(t.name) || 'Комната', type: t.type === 'vacuum' ? 'vacuum' : 'thermostat',
                     climate: t.type === 'vacuum' ? '' : trimStr(t.climate), quick: cleanQuick(t.quick) };
        });
        b.quick = cleanQuick(b.quick);
        b.heating.mode = trimStr(b.heating.mode);
        b.heating.boiler = b.status.boiler;                   // одна сущность котла на оба блока
        b.heating.zones = cleanZones(b.heating.zones);
        b.safety.zones = cleanZones(b.safety.zones);
        b.safety.valves = cleanDevs(b.safety.valves);
        ['reset', 'coLevel', 'coStatus', 'gasLevel', 'gasAlarm'].forEach(function (k) { b.safety[k] = trimStr(b.safety[k]); });
        b.status.leaks = b.safety.zones.map(function (z) { return { entity: z.entity, name: z.name }; });  // тревога в шапке
        b.vacuum.entity = trimStr(b.vacuum.entity);
        b.vacuum.battery = trimStr(b.vacuum.battery);
        if (!b.vacuum.battery) delete b.vacuum.battery;
        ['status', 'cleanTime', 'cleanArea', 'currentRoom'].forEach(function (k) {
            b.vacuum[k] = trimStr(b.vacuum[k]);
            if (!b.vacuum[k]) delete b.vacuum[k];
        });
        // Комната — скрипт уборки, номер на карте (+ имя на карте) или старая кнопка Miot.
        // Раньше здесь оставались только комнаты с кнопкой: скрипты и номера отбрасывались
        // ещё в браузере, и на панели комнат не было.
        b.vacuum.rooms = (b.vacuum.rooms || []).map(function (r) {
            var o = { name: trimStr(r.name) }, seg = parseInt(r.segment, 10);
            if (trimStr(r.script)) o.script = trimStr(r.script);
            if (seg > 0 && seg < 256) o.segment = seg;
            if (trimStr(r.map)) o.map = trimStr(r.map);
            if (trimStr(r.button)) o.button = trimStr(r.button);
            return o;
        }).filter(function (r) { return r.script || r.segment || r.button; });
        if (!b.vacuum.entity) delete b.vacuum;
        else b.vacuum.rooms = b.vacuum.rooms.slice(0, MAX_VAC_ROOMS);
        b.startTile = b.tiles.length ? Math.min(Math.max(parseInt(b.startTile, 10) || 0, 0), b.tiles.length - 1) : 0;
        delete b.ha.tokenSet; delete b.ha.link;
        return b;
    }

    function save() {
        if (!cfg) { NW.toast('Настройки ещё не загружены'); return; }
        var body = buildBody();
        if (!body.tiles.length) { NW.toast('Нужен хотя бы один экран'); return; }
        var all = collectEntities(body);
        var bad = '';
        var uniq = {};
        all.forEach(function (e) {
            if (e.indexOf('.') < 1 || e.length > MAX_ID_LEN) bad = e;
            uniq[e] = 1;
        });
        var total = Object.keys(uniq).length;
        if (bad) {
            NW.toast(bad.indexOf('.') < 1 ? 'Некорректная сущность: ' + bad + ' (нужен вид домен.имя)'
                : 'Слишком длинный entity_id (больше ' + MAX_ID_LEN + ' символов): ' + bad);
            return;
        }
        if (total > MAX_ENTITIES) { NW.toast('Слишком много сущностей: ' + total + ' из ' + MAX_ENTITIES); return; }

        return fetch(API.panel, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify(body)
        }).then(function (r) {
            return r.text().then(function (t) {
                var d = {};
                try { d = t ? JSON.parse(t) : {}; } catch (e) { d = {}; }
                if (!r.ok) throw new Error(d.error || ('ошибка ' + r.status));
                return d;
            });
        }).then(function () {
            NW.toast('Сохранено. Панель перезапускается…');
        }).catch(function (e) { fail(e); throw e; });
    }

    /* ================================================================
       РАЗДЕЛ «СИСТЕМА»: ОТОБРАЖАЕМОЕ ИМЯ ПАНЕЛИ
       ================================================================

       «Систему» рисует библиотека (сетевое имя = wifi.hostname). Своё поле
       ставим рядом, как у Beok: [отображаемое имя][сетевое имя][Сохранить].
       Имя живёт в panel.json (docs/panel-json.md, ключ name) и попадает на
       панель как название комнаты её собственного термостата. Устройство в
       Home Assistant (MQTT) называется сетевым именем, не этим. */

    var NAME_ID = 'devName';

    function ensureNameField() {
        var box = document.querySelector('#sp_sys .names');
        if (!box || $(NAME_ID)) return;
        var f = document.createElement('div');
        f.className = 'field';
        f.innerHTML = '<label for="' + NAME_ID + '">Отображаемое имя</label>' +
            '<input id="' + NAME_ID + '" maxlength="32" placeholder="Спальня" autocomplete="off" spellcheck="false">';
        box.insertBefore(f, box.firstChild);
        box.className = 'names two';  // две колонки: имя и сетевое имя
        var btn = box.querySelector('[data-save]');
        if (btn) btn.addEventListener('click', saveName);
        fillName();
    }

    function fillName() {
        var inp = $(NAME_ID);
        if (inp && cfg) inp.value = cfg.name || '';
    }

    /* Имя изменилось — пишем panel.json (панель перезапустится). Не изменилось —
       молчим: сетевое имя сохранит библиотека своим запросом. */
    function saveName() {
        var inp = $(NAME_ID);
        if (!inp || !cfg) return;
        var v = String(inp.value || '').trim();
        if (v === String(cfg.name || '').trim()) return;
        cfg.name = v;
        save();
    }

    /* Число занятых слотов кэша для подсказки в разделах (одинаковые сущности считаются один раз) */
    function entityCount() {
        if (!cfg) return 0;
        var b = buildBody();
        var u = {};
        collectEntities(b).forEach(function (e) { u[e] = 1; });
        return Object.keys(u).length;
    }

    /* ================================================================
       РАЗДЕЛ «HOME ASSISTANT»
       ================================================================ */

    function fillHa() {
        if (!cfg) return;
        $('haHost').value = cfg.ha.host || '';
        $('haPort').value = cfg.ha.port || 8123;
        $('haToken').value = '';
        $('haTokenHint').textContent = cfg.ha.tokenSet
            ? 'Токен задан. Оставьте поле пустым, чтобы не менять.'
            : 'Токен не задан.';
    }

    function collectHa() {
        cfg.ha.host = $('haHost').value.trim();
        cfg.ha.port = parseInt($('haPort').value, 10) || 8123;
        cfg.ha.newToken = $('haToken').value.trim();
    }

    /* «Проверить связь»: пингуем HA через панель (POST /api/panel/ha-check).
       Отправляем то, что сейчас в полях, — можно проверить до «Сохранить». */
    function bindHaCheck() {
        var btn = $('haCheck');
        if (!btn) return;
        btn.addEventListener('click', function () {
            var host = $('haHost').value.trim();
            if (!host) { NW.toast('Укажите адрес Home Assistant'); return; }
            var port = parseInt($('haPort').value, 10) || 8123;
            var token = $('haToken').value.trim();
            btn.disabled = true;
            NW.toast('Проверяю связь с Home Assistant…');
            fetch('/api/panel/ha-check', {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ host: host, port: port, token: token })
            }).then(function (r) {
                return r.json().then(function (d) { return { ok: r.ok, d: d }; });
            }).then(function (x) {
                btn.disabled = false;
                if (!x.ok) { NW.toast(x.d && x.d.error ? x.d.error : 'Ошибка проверки'); return; }
                if (x.d.link === 'online') NW.toast('Связь есть · ' + x.d.ms + ' мс');
                else if (x.d.link === 'auth') NW.toast('Токен отклонён (401)');
                else NW.toast('Нет связи (код ' + x.d.code + ')');
            }).catch(function (e) {
                btn.disabled = false;
                fail(e);
            });
        });
    }

    /* ================================================================
       ПОДСКАЗКИ СУЩНОСТЕЙ И ЗАПРОСЫ К HA (для вкладки «Экраны»)
       ================================================================ */

    var candLoaded = false;   // список кандидатов для подсказок уже загружен
    var candNames = {};       // entity_id -> имя из HA (для автозаполнения)

    function fillCandidates(all) {
        var h = '';
        candNames = {};
        (all || []).forEach(function (c) {
            candNames[c.entity] = c.name || '';
            h += '<option value="' + esc(c.entity) + '">' + esc(c.name || '') + '</option>';
        });
        $('entList').innerHTML = h;
        candLoaded = true;
    }

    function callImport() {
        return fetch('/api/panel/import', { method: 'POST' }).then(function (r) {
            return r.text().then(function (t) {
                var d = {};
                try { d = t ? JSON.parse(t) : {}; } catch (e) { d = {}; }
                if (!r.ok || d.error) throw new Error(d.error || ('ошибка ' + r.status));
                return d;
            });
        });
    }

    /* Список сущностей только по нужным доменам (пикеры «Экранов»). Полный импорт
       тянет ещё и все sensor.* и на слабом канале может не дойти — этот запрос лёгкий,
       поэтому термостат/свет можно выбрать, не дожидаясь комнат. Пустой список =
       все домены, которые вообще предлагаются. */
    function callList(doms) {
        return fetch(API.list, {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ dom: (doms || []).join(',') })
        }).then(function (r) {
            return r.text().then(function (t) {
                var d = {};
                try { d = t ? JSON.parse(t) : {}; } catch (e) { d = {}; }
                if (!r.ok || d.error) throw new Error(d.error || ('ошибка ' + r.status));
                return d;
            });
        });
    }

    /* Подсказки при ручном добавлении: список грузим при первом фокусе в поле сущности */
    function loadCandidates() {
        if (candLoaded) return;
        candLoaded = true;   // не долбим HA повторно, даже если запрос не удался
        callImport().then(function (d) { fillCandidates(d.all); })
            .catch(function (e) {
                // Причину показываем: молча пустой список выглядит как «в HA ничего нет»
                NW.toast('Home Assistant: ' + (e && e.message ? e.message : e) + ' — подсказки сущностей недоступны');
            });
    }

    /* ================================================================
       ЗАПУСК
       ================================================================ */

    /* Общий доступ для screens.js: конфигурация, сохранение,
       подсказки сущностей, пометка «не сохранено» */
    window.PanelApp = {
        cfg: function () { return cfg; },
        save: save,
        touch: touch,
        loadCandidates: loadCandidates,
        names: function () { return candNames; },
        entityCount: entityCount,
        maxEntities: MAX_ENTITIES,
        maxVacRooms: MAX_VAC_ROOMS,
        callImport: callImport,
        callList: callList,
        fillCandidates: fillCandidates
    };

    NW.setup({
        type: 'panel',
        filesText: 'Wi-Fi, MQTT и сервисы — без паролей. Экраны и токен Home Assistant хранятся отдельно (panel.json).'
    });

    document.addEventListener('DOMContentLoaded', function () {
        /* Раздел «Home Assistant» показываем сразу под MQTT: NW.setup() уже
           дописал общие разделы, мы лишь передвигаем свою кнопку в #snav. */
        var haBtn = document.querySelector('#snav [data-s="ha"]');
        var mqttBtn = document.querySelector('#snav [data-s="mqtt"]');
        if (haBtn && mqttBtn) mqttBtn.parentNode.insertBefore(haBtn, mqttBtn.nextSibling);

        NW.onState(function () {
            if (!cfg) loadCfg();
        });

        // Данные раздела — при открытии: конфигурация уже в памяти, правки не теряем
        NW.onSection(function (key) {
            if (key === 'ha') fillHa();
            if (key === 'sys') { ensureNameField(); fillName(); }
        });
        // Раздел «Home Assistant» сохраняется всем panel.json (прибор пишет файл целиком)
        NW.onSave(function (key) {
            if (key !== 'ha') return;
            save();
            return true;
        });

        bindHaCheck();
        loadCfg();
        setTimeout(ensureNameField, 0);  // общие разделы библиотека дописала в своём init()
    });
})();
