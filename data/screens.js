/* screens.js — вкладка «Экраны» (настенная панель ESP32-4848S040C).
 *
 * Повторяет устройство: лента экранов в порядке свайпа → превью 480×480 →
 * инспектор выбранного элемента. Кликнул ячейку на превью — настраиваешь её.
 * Отрисовка экранов взята из docs/ui-mockup-v2.html (экраны панели), данные —
 * из /api/panel; состояния сущностей — /api/panel/entities; список для выбора —
 * /api/panel/import; сохранение — POST /api/panel целиком (через PanelApp.save).
 *
 * «Что показывать» (экраны, сущности, подписи, значки) хранится в /panel.json и
 * правится здесь; «как выглядит» (координаты, цвета, шрифты) — только прошивка.
 *
 * ES5 без стрелок и шаблонных строк (Samsung Internet на SM-T285, Chrome 106).
 */
(function () {
    'use strict';

    var MAX_ENTITIES = 96;          // как HaCache::MAX в прошивке
    var entsLoading = false;        // запрос состояний уже в пути
    var allPromise = null;          // текущий запрос списка из HA (loadAll)

    function APP() { return window.PanelApp; }
    function M() { return APP() && APP().cfg(); }
    function $(id) { return document.getElementById(id); }
    function esc(s) { return NW.esc(s); }
    function fail(e) { NW.toast('Ошибка: ' + (e && e.message ? e.message : e)); }

    /* ===================== Иконки ===================== */

    // Значки ячеек нижней панели — как в иконочном шрифте прошивки (UiIcons.h)
    var I = {
        bulb: '<path d="M9 18h6M10 21h4M12 3a6 6 0 0 0-3.5 10.9c.6.5 1 1.2 1 2.1h5c0-.9.4-1.6 1-2.1A6 6 0 0 0 12 3z"/>',
        tree: '<path d="M12 2l5 7h-3l4 6h-4l3 4H7l3-4H6l4-6H7z"/><path d="M12 19v3"/>',
        power: '<path d="M12 3v9"/><path d="M6.6 6.6a8 8 0 1 0 10.8 0"/>',
        sun: '<circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/>',
        moon: '<path d="M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z"/>',
        lock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4"/>',
        vac: '<circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="3"/><path d="M12 3v3"/>',
        fan: '<circle cx="12" cy="12" r="2"/><path d="M12 10c0-4 1-7 4-7s3 4-2 7M14 12c4 0 7 1 7 4s-4 3-7-2M12 14c0 4-1 7-4 7s-3-4 2-7M10 12c-4 0-7-1-7-4s4-3 7 2"/>',
        therm: '<path d="M14 4a2 2 0 0 0-4 0v9.1a4 4 0 1 0 4 0z"/><path d="M12 9v5"/>',
        shield: '<path d="M12 3l8 4v5c0 5-3.4 8-8 9-4.6-1-8-4-8-9V7z"/>',
        flame: '<path d="M12 3s5 4.5 5 9a5 5 0 0 1-10 0c0-2.2 1-3.8 2-5 .4 2 1.5 2.6 1.5 2.6S12 6 12 3z"/>',
        shade: '<rect x="3" y="4" width="18" height="16" rx="2.5"/><path d="M3 9h18"/>',
        wx: '<path d="M7 18h9a4 4 0 0 0 0-8 5.5 5.5 0 0 0-10.5 1.5A3.2 3.2 0 0 0 7 18z"/>'
    };
    function svg(n, sw) {
        return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="' + (sw || 2) +
               '" stroke-linecap="round" stroke-linejoin="round">' + (I[n] || '') + '</svg>';
    }
    /* Значки ячеек нижней панели — ровно те, что есть в шрифте панели (UiIcons.h,
       quickIcon в UiBinding.cpp). Рисуются глифами MDI из спрайта q-…, поэтому
       превью совпадает с экраном. */
    var QUICK_ICONS = [['bulb', 'Свет'], ['strip', 'Подсветка'], ['garland', 'Гирлянда'], ['tree', 'Ёлка'],
                       ['vac', 'Пылесос'], ['home', 'Домой'], ['socket', 'Розетка'], ['fan', 'Вентилятор']];
    var QUICK_LEGACY = { spark: 'garland' };   // прежние имена из panel.json
    function qic(n) { return '<svg class="i f" viewBox="0 0 24 24"><use href="#q-' + n + '"/></svg>'; }
    function isSeg(id) { return /^button\..*_segment_\d+$/.test(id || ''); }
    /* Ячейка «Уборка комнаты»: кнопка …_segment_N (Xiaomi Miot) или vacuum.* с action
       «seg:N» (интеграция Roborock) — как quickSeg в UiBinding.cpp */
    function qSeg(q) {
        if (isSeg(q.entity)) return +/_segment_(\d+)$/.exec(q.entity)[1];
        var m = /^seg:(\d+)$/.exec(q.action || '');
        return (/^vacuum\./.test(q.entity || '') && m) ? +m[1] : 0;
    }
    /* Какой значок и подпись покажет панель (как quickIcon/quickName в UiBinding.cpp) */
    function quickIconOf(q) {
        var n = QUICK_LEGACY[q.icon] || q.icon;
        if (QUICK_ICONS.some(function (x) { return x[0] === n; })) return n;
        var dom = String(q.entity || '').split('.')[0];
        if (qSeg(q)) return 'vac';
        if (dom === 'vacuum') return q.action === 'dock' ? 'home' : 'vac';
        if (isSeg(q.entity)) return 'vac';
        if (dom === 'fan') return 'fan';
        return 'bulb';
    }
    function quickNameOf(q) {
        if (q.name) return q.name;
        var dom = String(q.entity || '').split('.')[0];
        if (qSeg(q)) return 'Уборка';
        if (dom === 'vacuum') return q.action === 'dock' ? 'Домой' : q.action === 'pause' ? 'Пауза' : 'Пылесос';
        if (dom === 'scene') return 'Сцена';
        if (dom === 'script') return 'Сценарий';
        if (dom === 'fan') return 'Вентилятор';
        if (dom === 'button') return isSeg(q.entity) ? 'Уборка' : 'Кнопка';
        return 'Свет';
    }
    // Значки превью — из спрайта (одноцветные, как в LVGL)
    function ic(n, c) { return '<svg class="i ' + (c || '') + '" viewBox="0 0 24 24"><use href="#i-' + n + '"/></svg>'; }
    // Цветные значки погоды — из спрайта (wx-…), рисуются без наследования currentColor
    function wxi(n, cls) { return '<svg class="wx ' + (cls || '') + '" viewBox="0 0 100 100"><use href="#wx-' + n + '"/></svg>'; }

    /* ===================== Модель (/panel.json) ===================== */

    var sel = { screen: 't0', el: 'tile' };
    var dirty = false;
    var ORIG = null;                 // снимок конфигурации для «Отменить»

    function getP(p) {
        var a = p.split('.'), o = M();
        for (var i = 0; i < a.length && o != null; i++) o = o[a[i]];
        return o;
    }
    function setP(p, v) {
        var a = p.split('.'), o = M();
        for (var i = 0; i < a.length - 1; i++) { if (o[a[i]] == null) o[a[i]] = {}; o = o[a[i]]; }
        o[a[a.length - 1]] = v;
        dirty = true; renderAll();
    }
    /* То же, что setP, но без перерисовки — для ввода текста по символу */
    function setPQuiet(p, v) {
        var a = p.split('.'), o = M();
        for (var i = 0; i < a.length - 1; i++) { if (o[a[i]] == null) o[a[i]] = {}; o = o[a[i]]; }
        o[a[a.length - 1]] = v;
        dirty = true;
        if ($('scDirty')) $('scDirty').classList.toggle('on', dirty);
    }
    function replaceCfg(src) {
        var c = M();
        Object.keys(c).forEach(function (k) { delete c[k]; });
        Object.keys(src).forEach(function (k) { c[k] = src[k]; });
    }

    /* ===================== Сущности Home Assistant ===================== */

    var ENTS = {};      // entity_id -> состояние из /api/panel/entities
    var ALL = [];       // [{entity, name}] из /api/panel/import
    var ALLMAP = {};    // entity_id -> имя
    var AREA = {};      // entity_id -> помещение (из комнат импорта)
var haveAll = false; // список HA получен (иначе «не найдено» не ставим)
var loadingAll = false;
var ALL_ERR = '';    // почему список из HA не пришёл — показываем в пикере
var HAVEDOM = {};    // домены, по которым список уже получен (лёгкий запрос)
var HAVEENT = {};    // entity_id, уже добавленные в ALL
var loadingDoms = '';// какие домены запрашиваются сейчас

    function fmtDom(id, e) {
        var dom = id.split('.')[0];
        if (e.state === 'unavailable' || e.state === 'unknown') return 'недоступен';
        var on = e.state === 'on';
        if (dom === 'light') { if (!on) return 'выкл'; return (e.brightness >= 0 ? 'вкл ' + Math.round(e.brightness * 100 / 255) + '%' : 'вкл'); }
        if (dom === 'switch' || dom === 'input_boolean' || dom === 'fan') return on ? 'вкл' : 'выкл';
        if (dom === 'climate') {
            var s = (e.cur !== undefined ? e.cur.toFixed(1) + '°' : '—');
            if (e.set !== undefined) s += ' → ' + e.set.toFixed(1) + '°';
            return s;
        }
        if (dom === 'binary_sensor') return on ? 'да' : 'нет';
        if (dom === 'vacuum') return e.state;
        return e.state + (e.unit ? ' ' + e.unit : '');
    }

    function entInfo(id) {
        // Пустой идентификатор — тоже полноценный объект: вызывающие читают .st/.on
        if (!id) return { none: true, id: '', name: '', on: false, na: false, area: '', st: '—', known: true };
        var e = ENTS[id];
        // Красим только то, что HA сам называет недоступным. Нет в кэше панели —
        // значит ещё не сохранено (панель подписывается после перезапуска), это не ошибка.
        // У кнопок и сцен «unknown» — обычное состояние «ещё ни разу не нажимали».
        var dom = id.split('.')[0], stateless = dom === 'button' || dom === 'scene';
        var na = !!e && (e.state === 'unavailable' || (e.state === 'unknown' && !stateless));
        var on = !!e && (e.state === 'on' || e.state === 'cleaning' || e.state === 'returning');
        return {
            id: id, name: ALLMAP[id] || id, on: on, na: na, area: AREA[id] || '',
            st: e ? fmtDom(id, e) : '—',
            known: haveAll ? Object.prototype.hasOwnProperty.call(ALLMAP, id) : true
        };
    }
    function isBad(id) { var i = entInfo(id); return !!(id && (i.na || !i.known)); }

    /* ===== Экран панельного термостата: есть всегда и не удаляется =====
     * Панель — сам термостат (SHT41 + реле), его экран в списке обязателен;
     * термостаты из HA добавляются отдельными экранами. */

    function isOwnThermostat(t) { return !!t && t.type === 'thermostat' && !t.climate; }

    function ownCount(c) { return ((c && c.tiles) || []).filter(isOwnThermostat).length; }

    /// Последний экран панельного термостата: источник, тип и удаление заблокированы
    function ownLocked(t) { return isOwnThermostat(t) && ownCount(M()) === 1; }

    function ensureOwnScreen(c) {
        if (!c) return false;
        if (!c.tiles) c.tiles = [];
        if (c.tiles.some(isOwnThermostat)) return false;
        c.tiles.unshift({ name: 'Термостат', type: 'thermostat', climate: '', quick: [] });
        if (c.startTile) c.startTile++;
        return true;
    }

    /* Все используемые entity_id с указанием экрана и элемента */
    function usedEntities() {
        var c = M(), u = [];
        if (!c) return u;
        function add(id, scr, el) { if (id) u.push({ id: id, scr: scr, el: el }); }
        add(c.status && c.status.outdoor, '*', 'wifi');
        add(c.status && c.status.outdoor, 'wx', 'room');
        add(c.status && c.status.boiler, '*', 'boiler');
        (c.tiles || []).forEach(function (t, i) {
            add(t.climate, 't' + i, 'dial');
            (t.quick || []).forEach(function (q, j) { add(q.entity, 't' + i, 'q' + j); });
        });
        var v = c.vacuum || { rooms: [] };
        if ((c.tiles || []).some(function (t) { return t.type === 'vacuum'; })) {
            add(v.entity, 'vac', 'vac');
            (v.rooms || []).forEach(function (r) { add(r.button, 'vac', 'rooms'); });
            add(v.currentRoom, 'vac', 'vac');
        }
        var H = c.heating || {}, S = c.safety || {};
        // Привязка к блокам превью: красная точка — на том блоке, где ошибка
        add(H.mode, 'heat', 'mode');
        (H.zones || []).forEach(function (z, i) { add(z.entity, 'heat', 'hz' + i); add(z.toggle, 'heat', 'hz' + i); });
        (S.valves || []).forEach(function (x, i) { add(x.entity, 'sec', 'sv' + i); });
        (S.zones || []).forEach(function (z, i) { add(z.entity, 'sec', 'sz' + i); add(z.toggle, 'sec', 'sz' + i); });
        add(S.reset, 'sec', 'reset');
        ['coLevel', 'coStatus', 'gasLevel', 'gasAlarm'].forEach(function (k) { add(S[k], 'sec', 'air'); });
        return u;
    }
    function badOn(scr, el) {
        return usedEntities().some(function (u) {
            return (u.scr === scr || u.scr === '*' || scr === '*') && (!el || u.el === el || el === '*') && isBad(u.id);
        });
    }

    /* Состояния сущностей из кэша панели — один раз при открытии вкладки «Экраны».
       Периодически не опрашиваем: редактору живые значения не нужны (нужна лишь
       подсветка несуществующих/недоступных сущностей), а лишние запросы грузят
       однопоточный веб-сервер ESP32 и сбивают ввод в полях. Новая сущность в кэш
       панели попадает только после сохранения, поэтому после выбора в пикере
       перезапрашивать нечего — её проверяет список HA (loadAll). */
    /* force — по кнопке «Обновить из HA»: и при скрытой вкладке, и с ошибкой наружу. */
    function refreshEnts(force) {
        if (!force && (!$('v_screens') || !$('v_screens').offsetParent)) return Promise.resolve();  // вкладка скрыта
        if (entsLoading) return Promise.resolve();
        entsLoading = true;
        return fetch('/api/panel/entities', { cache: 'no-store' }).then(function (r) {
            if (!r.ok) throw new Error('состояния панели: ошибка ' + r.status);
            return r.json();
        }).then(function (d) {
            ENTS = {};
            (d.entities || []).forEach(function (e) { ENTS[e.id] = e; });
            if ($('v_screens') && $('v_screens').offsetParent) renderLive();
        }).catch(function (e) {
            if (force) throw e;   /* без кнопки — следующая попытка при новом открытии вкладки */
        }).then(function () { entsLoading = false; }, function (e) { entsLoading = false; throw e; });
    }
    function loadAll(force) {
        // Один запрос к HA. Если не удался — не долбим: следующий по кнопке
        // «выбрать» или «найти сегменты», а не на каждой отрисовке.
        if (loadingAll) return allPromise;                // запрос уже идёт — ждём его же
        if (haveAll && !force) return Promise.resolve(true);
        loadingAll = true;
        return (allPromise = APP().callImport().then(function (d) {
            ALL = d.all || [];
            ALLMAP = {}; AREA = {}; HAVEDOM = {}; HAVEENT = {};
            ALL.forEach(function (e) { ALLMAP[e.entity] = e.name || ''; HAVEENT[e.entity] = 1; });
            (d.rooms || []).forEach(function (r) {
                (r.devices || []).forEach(function (x) { AREA[x.entity] = r.name; });
            });
            haveAll = true;
            ALL_ERR = '';
            renderLive();
            return true;
        }).catch(function (e) {
            // Причину не скрываем: её видно в пикере («Не удалось получить список…»),
            // иначе пустой список выглядит как «в HA ничего нет».
            ALL_ERR = (e && e.message) ? e.message : 'запрос к Home Assistant не удался';
            return false;
        }).then(function (ok) {
            loadingAll = false;
            if ($('pick') && $('pick').classList.contains('open')) renderPicker();
            return ok;
        }));
    }

    /* Кнопка «Обновить из HA»: заново список устройств (имена, комнаты, новые сущности)
       и состояния из кэша панели — без перезагрузки страницы. Конфиг и несохранённые
       правки не трогаем: меняется только то, что подсвечивает проблемы и наполняет пикер. */
    function reloadHa() {
        var b = $('scReload');
        if (!b || b.classList.contains('busy')) return;
        b.classList.add('busy');
        b.disabled = true;
        HAVEDOM = {};        // списки по доменам в пикере тоже перезапросятся
        var entsErr = '';
        loadAll(true).then(function (ok) {
            return refreshEnts(true).catch(function (e) { entsErr = e && e.message ? e.message : String(e); }).then(function () { return ok; });
        }).then(function (ok) {
            renderAll();
            if (!ok) NW.toast('Не удалось получить список из Home Assistant: ' + ALL_ERR);
            else if (entsErr) NW.toast('Список из HA обновлён, но ' + entsErr);
            else NW.toast('Обновлено из Home Assistant: ' + ALL.length + ' сущностей');
        }).then(function () {
            b.classList.remove('busy');
            b.disabled = false;
        });
    }

    /* Список по доменам (climate для термостатов и т.д.) — отдельным лёгким
       запросом: не ждём полный импорт со всеми sensor.*, он может не дойти. */
    function loadDoms(doms, force) {
        var need = [];
        (doms || []).forEach(function (d) {
            if (!d) return;
            if (force) delete HAVEDOM[d];
            if (!HAVEDOM[d] && need.indexOf(d) < 0) need.push(d);
        });
        if (!need.length || (loadingDoms && !force)) return;
        loadingDoms = need.join(',');
        APP().callList(need).then(function (d) {
            (d.all || []).forEach(function (e) {
                ALLMAP[e.entity] = e.name || '';
                if (HAVEENT[e.entity]) return;
                HAVEENT[e.entity] = 1;
                ALL.push({ entity: e.entity, name: e.name || '' });
            });
            need.forEach(function (d2) { HAVEDOM[d2] = 1; });
            ALL_ERR = '';
        }).catch(function (e) {
            ALL_ERR = (e && e.message) ? e.message : 'запрос к Home Assistant не удался';
        }).then(function () {
            loadingDoms = '';
            if ($('pick') && $('pick').classList.contains('open')) renderPicker();
        });
    }

    /* ===================== Лента экранов ===================== */

    function screenList() {
        var c = M(), L = [];
        if (!c) return L;
        (c.tiles || []).forEach(function (t, i) {
            // Имя экрана панельного термостата — «Отображаемое имя» панели (Настройки → Система)
            var nm = (isOwnThermostat(t) && c.name) ? c.name : (t.name || 'Комната');
            L.push({
                id: 't' + i, grp: 'Экраны · свайп', ico: t.type === 'vacuum' ? 'vac' : 'therm',
                name: nm,
                sub: t.type === 'vacuum' ? 'Пылесос' : (t.climate ? t.climate : 'Свой · SHT41 + реле'),
                star: c.startTile === i, drag: true
            });
        });
        L.push({ id: 'wx', grp: 'Окна', ico: 'wx', name: 'Погода', sub: 'тап по значку погоды на дайяле' });
        L.push({ id: 'sec', grp: 'Окна', ico: 'shield', name: 'Безопасность', sub: 'тап по щиту в шапке' });
        L.push({ id: 'heat', grp: 'Окна', ico: 'flame', name: 'Отопление', sub: 'тап по котлу в шапке' });
        L.push({ id: 'shade', grp: 'Окна', ico: 'shade', name: 'Шторка', sub: 'свайп вниз от шапки' });
        return L;
    }

    /* Переставить экран from на место to (порядок = порядок свайпа на панели).
       Стартовый экран «едет» вместе со своим тайлом, а не остаётся на индексе. */
    function moveTile(from, to) {
        var c = M();
        if (!c || isNaN(from) || isNaN(to) || from === to) return;
        if (from < 0 || to < 0 || from >= c.tiles.length || to >= c.tiles.length) return;
        var t = c.tiles.splice(from, 1)[0];
        c.tiles.splice(to, 0, t);
        if (c.startTile === from) c.startTile = to;
        else if (from < c.startTile && to >= c.startTile) c.startTile--;
        else if (from > c.startTile && to <= c.startTile) c.startTile++;
        sel = { screen: 't' + to, el: 'tile' };
        dirty = true; renderAll();
    }

    function renderStrip() {
        var host = $('scStrip');
        if (!host) return;
        var g = '', h = '';
        screenList().forEach(function (s) {
            if (s.grp !== g) { g = s.grp; h += '<div class="sc-grp">' + g + '</div>'; }
            var bad = badOn(s.id, '*') ? '<span class="bad" title="Есть проблемы"></span>' : '';
            h += '<button class="sc-sitem' + (sel.screen === s.id ? ' on' : '') + '" data-s="' + s.id + '"' +
                 (s.drag ? ' draggable="true"' : '') + '>' +
                 '<span class="ico">' + svg(s.ico) + '</span>' +
                 '<span class="t"><span class="n">' + esc(s.name) + (s.star ? '<span class="star" title="Стартовый">★</span>' : '') +
                 '</span><span class="s">' + esc(s.sub) + '</span></span>' +
                 bad + (s.drag ? '<span class="drag" title="Перетащите, чтобы изменить порядок">⋮⋮</span>' : '') + '</button>';
        });
        host.innerHTML = h;
        var items = host.querySelectorAll('.sc-sitem');
        for (var i = 0; i < items.length; i++) {
            (function (b) {
                b.onclick = function () {
                    sel = { screen: b.getAttribute('data-s'), el: b.getAttribute('data-s').charAt(0) === 't' ? 'tile' : 'window' };
                    renderAll();
                    setSheet(false);  // телефон: сначала видно превью выбранного экрана
                };
                if (b.getAttribute('draggable')) {
                    b.ondragstart = function (e) { e.dataTransfer.setData('text', b.getAttribute('data-s')); };
                    b.ondragover = function (e) { e.preventDefault(); b.classList.add('dragover'); };
                    b.ondragleave = function () { b.classList.remove('dragover'); };
                    b.ondrop = function (e) {
                        e.preventDefault();
                        b.classList.remove('dragover');
                        moveTile(+(e.dataTransfer.getData('text') || '').slice(1), +b.getAttribute('data-s').slice(1));
                    };
                }
            })(items[i]);
        }
    }

    /* ===================== Превью экрана 480×480 ===================== */

    function Z(el, cls, style, inner) {
        return '<div class="z ' + (cls || '') + (sel.el === el ? ' sel' : '') +
               (badOn(sel.screen, el) ? ' err' : '') + '" data-el="' + el + '" style="' + style + '">' + inner + '</div>';
    }

    // Шапка устройства: wifi, щит (кнопка «Безопасность»), переключатель комнат, часы
    function headerHtml(title, idx) {
        var c = M();
        var secBad = badOn('sec', '*');
        var prev = idx > 0 ? c.tiles[idx - 1].name : '';
        var next = idx < c.tiles.length - 1 ? c.tiles[idx + 1].name : '';
        return Z('wifi', 'hd', 'position:absolute;left:0;top:0;right:0;height:56px;z-index:5',
            '<div class="st">' + ic('wifi', 'ok') + Z('shield', 'shb', 'position:relative', ic('shield', secBad ? 'wrn' : 'ok')) + '</div>' +
            '<div class="sw"><span class="n">' + (prev ? '‹ ' + esc(prev) : '') + '</span><span class="c">' + esc(title) +
            '</span><span class="n">' + (next ? esc(next) + ' ›' : '') + '</span></div>' +
            '<div class="tm">20:42<small>Ср 14 окт</small></div>');
    }

    // Быстрая панель (3 ячейки)
    function quickHtml(t) {
        var out = '';
        for (var j = 0; j < 3; j++) {
            var q = (t.quick || [])[j] || {};
            var e = q.entity ? entInfo(q.entity) : null;
            var cls = 'qc', inner;
            // Значок и подпись — те же, что покажет панель (а не имя из HA)
            var qi = qic(quickIconOf(q)), qn = '<span>' + esc(quickNameOf(q)) + '</span>';
            if (!q.entity) { cls += ' na'; inner = '<span>—</span>'; }
            else if (e.na || !e.known) { cls += ' na'; inner = qi + qn; }
            else if (e.on) { cls += ' on'; inner = qi + qn; }
            else { inner = qi + qn; }
            out += Z('q' + j, cls, 'left:' + (12 + j * 156) + 'px;top:420px;width:148px;height:52px;position:absolute;z-index:1', inner);
        }
        return out;
    }

    // Дайял термостата: кольцо, центр, боковые блоки, ±, режимы
    function dialHtml(t) {
        var c = M();
        var R = 118, C = 150;
        function A(a) { return 135 + 270 * a; }
        function P(a) { return [C + R * Math.cos(a * Math.PI / 180), C + R * Math.sin(a * Math.PI / 180)]; }
        function arc(f0, f1) {
            var a = P(A(f0)), b = P(A(f1));
            return 'M' + a[0].toFixed(1) + ' ' + a[1].toFixed(1) + 'A' + R + ' ' + R + ' 0 ' + ((f1 - f0) * 270 > 180 ? 1 : 0) + ' 1 ' + b[0].toFixed(1) + ' ' + b[1].toFixed(1);
        }
        var ent = t.climate ? entInfo(t.climate) : null;
        var cur = t.climate ? (ent && !ent.na ? ent.st.split(' ')[0] : '—') : '21,8';
        var bo = entInfo(c.status && c.status.boiler);
        var heat = bo.on;                              // котёл греет: значок над уставкой и свечение
        var boTxt = bo.on ? 'греет' : (bo.na || !bo.known ? 'нет связи' : 'выкл');
        var out = outdoorDisplay(c);
        var p1 = P(A(0.58));
        return Z('dial', 'dial' + (heat ? ' heat' : ''), 'left:0;top:56px;width:480px;height:300px;position:absolute;z-index:1',
            '<div class="glow"></div>' +
            '<div class="ring"><svg viewBox="0 0 300 300">' +
            '<path d="' + arc(0, 1) + '" fill="none" stroke="#232A38" stroke-width="18" stroke-linecap="round"/>' +
            '<path d="' + arc(0, 0.58) + '" fill="none" stroke="hsl(152,62%,48%)" stroke-width="18" stroke-linecap="round"/>' +
            '<circle cx="' + p1[0].toFixed(1) + '" cy="' + p1[1].toFixed(1) + '" r="12" fill="#fff" stroke="hsl(152,58%,40%)" stroke-width="4"/>' +
            '</svg></div>' +
            '<div class="center"><div class="demand">' + ic('flame') + '</div>' +
            '<div class="big" style="color:hsl(150,62%,58%)">22.5<small>°C</small></div>' +
            '<div class="sub">' + ic('therm') + '<b>' + esc(cur) + '°</b></div></div>' +
            '<div class="side l"><div class="blk">' + ic('drop') + '<span class="v">45%</span><span class="s ok">комфорт</span></div>' +
            '<div class="blk"><span class="wico">' + wxi(out.icon) +
            '</span><span class="v">' + esc(out.val) + '</span></div></div>' +
            '<div class="side r"><div class="blk tap">' + ic('boiler', bo.on ? 'wrn' : '') + '<span class="t">котёл</span>' +
            '<span class="s" style="color:' + (bo.on ? '#E08A00' : '#8791A5') + '">' + boTxt + '</span></div>' +
            '<div class="blk">' + ic('clock') + '<span class="t">до 22:00</span><span class="v" style="font-size:18px">19.0°</span></div></div>' +
            '<button class="pm l" data-pm="minus">−</button><button class="pm r" data-pm="plus">+</button>')
            + Z('modes', 'modes', 'left:0;top:356px;width:480px;height:64px;position:absolute;z-index:1',
                '<div class="seg"><button class="on">Ручной</button><button>Авто</button><button>Эко</button></div>');
    }
    // Блок «улица»: weather.* — цветной значок по состоянию (как на панели) и
    // атрибут temperature цифрой; sensor.* — нейтральное облако и температура.
    var WX = {
        'sunny': 'sunny', 'clear-night': 'sunny',
        'partlycloudy': 'partly', 'cloudy': 'cloudy', 'fog': 'fog',
        'rainy': 'rainy', 'pouring': 'rainy', 'lightning': 'rainy', 'lightning-rainy': 'rainy',
        'snowy': 'snowy', 'hail': 'snowy', 'snowy-rainy': 'snowyrainy',
        'windy': 'windy', 'windy-variant': 'windy'
    };
    function deg(t) { return (t < 0 ? '−' + (-t) : '' + t) + '°'; }
    // Температура улицы: сначала атрибут temperature (в /api/panel/entities он «set»),
    // иначе — само состояние, если оно число (как strtof в прошивке).
    function outTemp(e) {
        if (!e) return null;
        if (typeof e.set === 'number') return Math.round(e.set);
        return /^-?\d+(\.\d+)?$/.test(e.state) ? Math.round(parseFloat(e.state)) : null;
    }
    function outdoorDisplay(c) {
        var id = c.status && c.status.outdoor, o = entInfo(id), e = id ? ENTS[id] : null;
        // Нет в кэше панели (ещё не подписана или кэш полон) — не падаем: имя из HA есть,
        // а значения нет, и раньше это ломало отрисовку экранов термостатов
        if (!id || !e || o.none || o.na || !o.known) return { val: '—', icon: 'nodata' };
        var n = outTemp(e), weather = String(id).split('.')[0] === 'weather';
        return { val: n === null ? (weather ? '—' : o.st) : deg(n),
                 icon: weather ? (WX[e.state] || 'partly') : 'nodata' };
    }

    // Окно «Погода» (UiWeatherScreen.cpp): прогноза в веб-API нет, поэтому ряды — пример;
    // шапка «Улица · сейчас …» берётся из статуса панели, как на устройстве.
    var WX_HOURS = [
        { t: '13:00', ic: 'sunny', p: '16%', v: 20 }, { t: '14:00', ic: 'sunny', p: '23%', v: 21 },
        { t: '15:00', ic: 'sunny', p: '30%', v: 21 }, { t: '16:00', ic: 'partly', p: '46%', v: 21 },
        { t: '17:00', ic: 'rainy', p: '63%', v: 19 }, { t: '18:00', ic: 'rainy', p: '79%', v: 18 },
        { t: '19:00', ic: 'rainy', p: '74%', v: 18 }, { t: '20:00', ic: 'cloudy', p: '68%', v: 17 }
    ];
    var WX_DAYS = [
        ['Сегодня', 'partly', '21°', '16°'], ['Сб', 'cloudy', '21°', '14°'],
        ['Вс', 'partly', '22°', '15°'], ['Пн', 'partly', '19°', '16°'],
        ['Вт', 'cloudy', '20°', '15°'], ['Ср', 'sunny', '19°', '15°']
    ];
    function wxHtml() {
        var c = M(), o = outdoorDisplay(c), h = '';
        var room = o.val === '—' ? 'Улица · нет данных'
                                 : 'Улица · сейчас ' + (o.val.charAt(0) === '−' ? o.val : '+' + o.val);
        // Шапка: назад · «Погода» (x=96) · улица справа
        h += Z('room', '', 'left:0;top:0;width:480px;height:56px;position:absolute;z-index:5',
            '<button class="back wxb" style="position:absolute;left:14px;top:6px">‹<span>Назад</span></button>' +
            '<span class="wx-ttl" style="position:absolute;left:96px;top:15px">Погода</span>' +
            '<span class="wx-room" style="position:absolute;right:14px;top:15px">' + esc(room) + '</span>');

        // Почасовой прогноз: столбики «время · значок · осадки» и кривая температуры
        var pill = '<svg viewBox="0 0 12 16"><path d="M6 2s5 5.2 5 8.6a5 5 0 0 1-10 0C1 7.2 6 2 6 2z"' +
                   ' fill="none" stroke="#CFE0F5" stroke-width="1.4"/></svg>';
        var cols = WX_HOURS.map(function (x, i) {
            return '<div class="wx-hcol" style="left:' + (8 + i * 58) + 'px;top:30px">' +
                   '<span class="wx-h">' + x.t + '</span>' + wxi(x.ic, 'wx-gi') +
                   '<span class="wx-pp">' + pill + x.p + '</span></div>';
        }).join('');
        h += Z('hours', '', 'left:0;top:56px;width:480px;height:126px;position:absolute;z-index:1',
            '<span class="wx-cap" style="top:2px">Почасовой прогноз</span>' + cols);

        // График: точки по формуле прошивки (yTop=34, yBot=106, шаг 58, x0=29)
        var mn = WX_HOURS[0].v, mx = mn;
        WX_HOURS.forEach(function (x) { if (x.v < mn) mn = x.v; if (x.v > mx) mx = x.v; });
        var span = Math.max(1, mx - mn), pts = [], poly = '', dots = '', lab = '';
        WX_HOURS.forEach(function (x, i) {
            pts.push([29 + i * 58, Math.round(106 - (x.v - mn) / span * (106 - 34))]);
        });
        pts.forEach(function (p, i) {
            poly += (i ? ' ' : '') + p[0] + ',' + p[1];
            dots += '<circle cx="' + p[0] + '" cy="' + p[1] + '" r="4.5"/>';
            lab += '<text x="' + p[0] + '" y="' + Math.max(0, p[1] - 12) + '">' + WX_HOURS[i].v + '°</text>';
        });
        h += Z('curve', '', 'left:0;top:182px;width:480px;height:118px;position:absolute;z-index:1',
            '<svg class="wx-curve" viewBox="0 0 464 116">' +
            '<polyline points="' + poly + '" fill="none" stroke="#E8EEF7" stroke-width="3" stroke-linejoin="round"/>' +
            '<g fill="#10131A" stroke="#E8EEF7" stroke-width="3">' + dots + '</g>' +
            '<g fill="#FFFFFF" font-size="20" text-anchor="middle">' + lab + '</g></svg>');

        // На неделю: день · значок · дневная · ночная (столбцы делят ширину поровну)
        var dcolW = Math.floor(480 / WX_DAYS.length), dcolX0 = (480 - dcolW * WX_DAYS.length) / 2;
        var dcols = WX_DAYS.map(function (d, i) {
            return '<div class="wx-dcol" style="left:' + (dcolX0 + i * dcolW) + 'px;top:34px;width:' + dcolW + 'px">' +
                   '<span class="wx-d' + (i ? '' : ' first') + '">' + esc(d[0]) + '</span>' +
                   wxi(d[1], 'wx-di') + '<span class="wx-hi">' + d[2] + '</span>' +
                   '<span class="wx-lo">' + d[3] + '</span></div>';
        }).join('');
        h += Z('days', '', 'left:0;top:300px;width:480px;height:180px;position:absolute;z-index:1',
            '<div class="wx-sep"></div><span class="wx-cap" style="top:4px">На неделю</span>' + dcols);
        return h;
    }

    // Пылесос: кольцо батареи, статус, комнаты, кнопки
    function vacHtml() {
        var c = M(), v = c.vacuum || { rooms: [] }, rooms = v.rooms || [];
        var ve = entInfo(v.entity);
        var cells = '';
        for (var i = 0; i < rooms.length && i < 7; i++) {   // 7 комнат + «Все» = сетка 4×2
            cells += '<div class="rc">' + esc(rooms[i].name) + '</div>';
        }
        cells += '<div class="rc all">Все</div>';
        return Z('vac', 'vtop', 'left:0;top:56px;width:480px;height:140px;position:absolute;z-index:1',
            '<div class="vring"><svg viewBox="0 0 120 120">' +
            '<circle cx="60" cy="60" r="52" fill="none" stroke="#232A38" stroke-width="11"/>' +
            '<circle cx="60" cy="60" r="52" fill="none" stroke="#2FBF60" stroke-width="11" stroke-linecap="round" stroke-dasharray="326 327" transform="rotate(-90 60 60)"/>' +
            '</svg><div class="in"><div class="pct">100%</div>' + ic('batt', 'ok') + '</div></div>' +
            '<div class="vinfo"><div class="vst"><span class="dot"></span>На базе</div>' +
            '<div class="vsub">' + esc(ve && !ve.none ? ve.name : 'пылесос не выбран') + '</div>' +
            '<div class="vsub">Готов к уборке</div></div>')
            + Z('rooms', 'rg', 'left:0;top:204px;width:480px;position:absolute;z-index:1', cells)
            + Z('btns', 'vb', 'left:0;top:340px;width:480px;position:absolute;z-index:1',
                '<button class="dock dis">' + ic('home') + 'Домой</button>' +
                '<button class="go">' + ic('play') + 'Убрать везде</button>');
    }

    /* Окно «Безопасность»: каждый кран, зона, «Воздух» и «Сброс» — отдельный блок
       превью. Пустой блок «+ …» добавляет элемент и сразу открывает его настройку. */
    var SEC_ZONES = 6, SEC_VALVES = 2, HEAT_ZONES = 8;   // как на экране панели / MaxZones
    function secHtml() {
        var c = M(), S = c.safety || {}, ZS = S.zones || [], VS = S.valves || [];
        var valves = '';
        for (var v = 0; v < SEC_VALVES; v++) {
            var x = VS[v];
            if (x) {
                var ve = entInfo(x.entity), na = !x.entity || ve.na || !ve.known, closed = !na && !ve.on;
                valves += Z('sv' + v, 'valve' + (closed ? ' closed' : na ? ' na' : ''), 'position:relative',
                    ic('drop') + '<span class="vn">' + esc(x.name || 'Кран') + '<b>' + (!x.entity ? 'не выбран' : na ? 'нет связи' : closed ? 'закрыт' : 'открыт') + '</b></span>' +
                    (na ? '' : '<span class="vbtn' + (closed ? ' open' : '') + '">' + (closed ? 'Открыть' : 'Закрыть') + '</span>'));
            } else if (v === VS.length) {
                valves += Z('svAdd', 'valve add', 'position:relative', ic('drop') + '+ кран');
            }
        }
        var zones = '';
        for (var i = 0; i < SEC_ZONES; i++) {
            var z = ZS[i];
            if (z) {
                var e = entInfo(z.entity), tg = z.toggle ? entInfo(z.toggle) : null;
                var cls = !z.entity ? 'empty' : (e.na || !e.known) ? 'off' : e.on ? 'bad'
                        : (tg && tg.known && !tg.na && !tg.on) ? 'off' : '';
                // Есть выключатель мониторинга — переключатель (как на панели); нет — «выкл» при отказе
                var tail = z.toggle ? '<span class="tg sm' + (cls === 'off' ? '' : ' on') + '"><i></i></span>'
                         : cls === 'off' ? '<small>выкл</small>' : '';
                zones += Z('sz' + i, 'zn ' + cls, 'position:relative', '<i></i>' + esc(z.name || 'Зона ' + (i + 1)) + tail);
            } else if (i === ZS.length) {
                zones += Z('szAdd', 'zn add', 'position:relative', '+ зона');
            }
        }
        var co = entInfo(S.coLevel), gas = entInfo(S.gasLevel), coSt = entInfo(S.coStatus), gasAl = entInfo(S.gasAlarm);
        var coBad = !!(S.coStatus && coSt.known && !coSt.na && !/безопасно|safe|ok|normal|норма|off/i.test(coSt.st || ''));
        var gasBad = !!(S.gasAlarm && gasAl.on);
        var leak = ZS.some(function (q) { return q.entity && entInfo(q.entity).on; });
        return Z('back', 'hd', 'left:0;top:0;width:480px;height:56px;position:absolute;z-index:5',
            '<button class="back">‹</button><div class="ttl">Безопасность</div>' +
            (leak ? '<span class="pill badp">' + ic('drop') + 'Протечка</span>' : '<span class="pill ok">' + ic('check') + 'В норме</span>'))
            + '<div class="sf" style="position:absolute;left:0;top:56px;width:480px;box-sizing:border-box">' +
                '<div class="cx"><div class="h"><h3>ВОДА</h3>' +
                    Z('reset', '', 'position:relative', '<button>Сброс тревоги</button>') + '</div>' +
                '<div class="vrow">' + valves + '</div>' +
                '<div class="zg">' + zones + '</div></div>' +
                Z('air', 'cx', 'position:relative',
                    '<div class="h"><h3>ВОЗДУХ</h3></div><div class="air">' +
                    '<div class="at ' + (coBad ? 'bad' : '') + '"><span class="n">Угарный газ (CO)</span><span class="v">' +
                    (!S.coLevel || co.na || !co.known ? '—' : esc(String(co.st).split(' ')[0])) + '<small>ppm</small></span></div>' +
                    '<div class="at ' + (gasBad ? 'bad' : '') + '"><span class="n">Метан (CH₄)</span><span class="v">' +
                    (!S.gasLevel || gas.na || !gas.known ? '—' : esc(String(gas.st).split(' ')[0])) + '<small>%</small></span></div></div>') +
                '<div class="sfhint">Тап по зоне — защита вкл/выкл; краны — кнопкой на плитке</div></div>';
    }

    // Окно «Отопление»: котёл, режим и каждая зона — отдельные блоки
    function heatHtml() {
        var c = M(), H = c.heating || {}, HZ = H.zones || [];
        var bo = entInfo(c.status && c.status.boiler);
        var modeEnt = entInfo(H.mode);
        var zones = '';
        for (var i = 0; i < HEAT_ZONES; i++) {
            var z = HZ[i];
            if (z) {
                var e = entInfo(z.entity), tg = z.toggle ? entInfo(z.toggle) : null, heat = !!(z.entity && e.on);
                zones += Z('hz' + i, 'zr', 'position:relative',
                    '<span class="d ' + (heat ? 'h' : '') + '"></span><span class="nm">' + esc(z.name || 'Зона ' + (i + 1)) +
                    '</span><span class="stt ' + (heat ? 'h' : '') + '">' + (!z.entity ? '—' : heat ? 'греет' : (tg && tg.on ? 'ждёт' : 'выкл')) +
                    '</span><span class="tg ' + (tg && tg.on ? 'on' : '') + '"><i></i></span>');
            } else if (i === HZ.length) {
                zones += Z('hzAdd', 'zr add', 'position:relative', '+ зона');
            }
        }
        var anyHeat = HZ.some(function (z) { return z.entity && entInfo(z.entity).on; });
        return Z('back', 'hd', 'left:0;top:0;width:480px;height:56px;position:absolute;z-index:5',
            '<button class="back">‹</button><div class="ttl">Отопление</div><span class="pill heatp">' + ic('flame') +
            (anyHeat ? 'Греет' : 'Покой') + '</span>')
            + '<div class="sf" style="position:absolute;left:0;top:56px;width:480px;box-sizing:border-box">' +
                '<div class="cx">' +
                    Z('boiler', 'rowx', 'position:relative', ic('boiler') + '<span>Котёл</span><span class="tg ' + (bo.on ? 'on' : '') + '"><i></i></span>') +
                    Z('mode', 'rowx', 'position:relative', ic('clock') + '<span>Режим</span><b>' + (H.mode && modeEnt && modeEnt.known ? esc(modeEnt.st) : '—') + ' ›</b>') +
                '</div>' +
                '<div class="cx"><div class="h"><h3>ЗОНЫ</h3></div>' + zones + '</div>' +
                '<div class="sfhint">Переключатель — термостат зоны вкл/выкл</div></div>';
    }

    // Шторка настроек (значения — из прошивки, здесь только вид по умолчанию)
    function shadeHtml() {
        // Сеть и адрес — те, по которым открыта эта страница; версия — из шапки
        var ver = ($('chip') && /\d/.test($('chip').textContent)) ? $('chip').textContent.trim() : 'v—';
        return '<div class="dimmer"></div>'
            + Z('wifi', 'shade', 'left:0;top:0;width:480px;height:452px;position:absolute;z-index:7',
                '<div class="grab"></div>' +
                '<div class="r" style="top:31px;height:64px">' + ic('wifi', 'ok') + '<div class="tx"><div class="a">Сеть Wi-Fi панели</div>' +
                '<div class="b">сигнал · ' + esc(location.hostname || 'IP панели') + '</div></div><button>Сменить</button></div>' +
                '<div class="r" style="top:103px;height:32px">' + ic('sun') + '<div class="slider"><i style="width:70%"></i><b style="left:70%"></b></div><span style="width:44px;text-align:right;font-size:15px">70%</span></div>' +
                '<div class="r" style="top:143px;height:32px">' + ic('moon') + '<div class="slider"><i style="width:3%"></i><b style="left:3%"></b></div><span style="width:44px;text-align:right;font-size:15px">3%</span></div>' +
                '<div class="srow" style="top:179px">' + ic('moon') + '<span class="lb">Погасить экран</span><button>15 с</button></div>' +
                '<div class="srow" style="top:227px">' + ic('area') + '<span class="lb">Листание страниц</span><button>Плавно</button></div>' +
                '<div class="srow" style="top:275px">' + ic('home') + '<span class="lb">Возврат на стартовый экран</span><button>Вкл</button></div>' +
                '<div class="tiles3" style="top:327px"><div class="tile3">' + ic('lock') + 'Блок. 30 с</div><div class="tile3">' + ic('moon') + 'Ночной</div><div class="tile3">' + ic('power') + 'Перезагрузка</div></div>' +
                '<div class="sfoot" style="top:411px">сетевое имя · ' + esc(ver) + ' · HA: подключён</div>');
    }

    /* Добавление элемента окна: новый элемент сразу с понятным именем (не пустой),
       возвращает data-el нового блока, чтобы открыть его настройку. */
    function addTo(path, item, prefix) {
        var a = path.split('.'), o = M();
        if (!o[a[0]]) o[a[0]] = {};
        if (!o[a[0]][a[1]]) o[a[0]][a[1]] = [];
        var L = o[a[0]][a[1]];
        L.push(item);
        dirty = true;
        return prefix + (L.length - 1);
    }
    var ADDERS = {
        szAdd: function () { var n = ((M().safety || {}).zones || []).length + 1; return addTo('safety.zones', { name: 'Зона ' + n, entity: '', toggle: '' }, 'sz'); },
        svAdd: function () { var n = ((M().safety || {}).valves || []).length + 1; return addTo('safety.valves', { name: n === 1 ? 'Ввод' : 'Кран ' + n, entity: '' }, 'sv'); },
        hzAdd: function () { var n = ((M().heating || {}).zones || []).length + 1; return addTo('heating.zones', { name: 'Зона ' + n, entity: '', toggle: '' }, 'hz'); }
    };

    function renderStage() {
        var scr = $('scScr');
        if (!scr || !M()) return;
        var c = M(), s = sel.screen, h = '', ttl = '', sub = '';
        if (s.charAt(0) === 't') {
            var i = +s.slice(1), t = c.tiles[i];
            if (!t) {
                var id = c.tiles.length ? 't0' : 'sec';
                sel = { screen: id, el: id.charAt(0) === 't' ? 'tile' : 'window' };
                return renderStage();
            }
            ttl = t.name;
            sub = (t.type === 'vacuum' ? 'пылесос' : 'термостат') + ' · ' + (i + 1) + ' из ' + c.tiles.length + (c.startTile === i ? ' · стартовый' : '');
            h = headerHtml(t.name, i) + (t.type === 'vacuum' ? vacHtml() : dialHtml(t)) + quickHtml(t);
            h = Z('tile', '', 'position:absolute;left:0;top:0;width:100%;height:100%;background:transparent;z-index:0', '') + h;
        } else if (s === 'wx') { ttl = 'Погода'; sub = 'окно · 8 часов и неделя'; h = wxHtml(); }
        else if (s === 'sec') { ttl = 'Безопасность'; sub = 'окно · вода и воздух'; h = secHtml(); }
        else if (s === 'heat') { ttl = 'Отопление'; sub = 'окно · котёл и зоны'; h = heatHtml(); }
        else { ttl = 'Шторка'; sub = 'свайп вниз · яркость, сеть'; h = shadeHtml(); }
        if ($('scTtl')) $('scTtl').textContent = ttl;
        if ($('scSub')) $('scSub').textContent = sub;
        scr.innerHTML = h;
        var zs = scr.querySelectorAll('.z');
        for (var k = 0; k < zs.length; k++) {
            zs[k].onclick = (function (z) {
                return function (e) {
                    e.stopPropagation();
                    var el = z.getAttribute('data-el');
                    if (ADDERS[el]) el = ADDERS[el]();   // «+ зона» / «+ кран»: создать и выбрать
                    sel.el = el;
                    renderAll();
                    setSheet(true);  // телефон: настройка элемента сразу поверх превью
                };
            })(zs[k]);
        }
        scr.onclick = function () { sel.el = s.charAt(0) === 't' ? 'tile' : 'window'; renderAll(); setSheet(true); };
        fitScreen();
    }

    function fitScreen() {
        var fit = $('scFit'), scr = $('scScr'), wrap = $('scScrwrap');
        if (!fit || !scr || !wrap) return;
        var r = fit.getBoundingClientRect();
        if (!r.width) return;
        var k = Math.max(.4, Math.min((r.width - 40) / 480, (r.height - 40) / 480, 1.2));
        scr.style.transform = 'scale(' + k + ')';
        wrap.style.width = wrap.style.height = (480 * k) + 'px';
    }

    /* ============ Инспектор-шторка на телефоне (≤860 px, см. screens.css) ============ */

    var sheetOpen = false;
    function isSheet() { return !!(window.matchMedia && window.matchMedia('(max-width:860px)').matches); }

    /* Раскрыть/свернуть. На широком экране инспектор — обычная колонка, класс ни на что не влияет. */
    function setSheet(open) {
        sheetOpen = !!open && isSheet();
        var sh = $('scInspSheet'), dim = $('scSheetDim'), bar = $('scSheetBar');
        if (sh) sh.classList.toggle('open', sheetOpen);
        if (dim) dim.classList.toggle('on', sheetOpen);
        if (bar) bar.setAttribute('aria-expanded', sheetOpen ? 'true' : 'false');
        if (sheetOpen && $('scInsp')) $('scInsp').scrollTop = 0;
        sheetTitle();
    }

    /* Строка свёрнутой шторки: что выбрано и подсказка */
    function sheetTitle() {
        var t = $('scSheetTtl'), sb = $('scSheetSub');
        if (!t) return;
        var hh = document.querySelector('#scInsp h3');
        t.textContent = hh ? hh.textContent.trim() : 'Настройка';
        if (sb) sb.textContent = sheetOpen ? 'нажмите, чтобы свернуть' : 'нажмите, чтобы настроить';
    }

    /* ===================== Инспектор ===================== */

    function entField(label, path, doms, hint) {
        var id = getP(path), e = id ? entInfo(id) : null;
        var cls = !id ? ' empty' : ((!e || e.na || !e.known) ? ' bad' : '');
        var dot = !id ? '' : ((e.na || !e.known) ? 'na' : (e.on ? 'on' : ''));
        return '<div class="field">' + (label ? '<label>' + label + '</label>' : '') +
            '<button class="ent' + cls + '" data-pick="' + path + '" data-doms="' + (doms || '') + '" data-ttl="' + esc(pickTitle(label)) + '">' +
            '<span class="d ' + dot + '"></span>' +
            '<span class="tx"><b>' + (id ? esc(e && e.known ? e.name : 'не найдена в HA') : 'не выбрано — нажмите, чтобы выбрать') + '</b>' +
            (id ? '<code>' + esc(id) + '</code>' : '') + '</span>' +
            '<span class="st">' + (e && e.known ? esc(e.st) : '') + '</span></button>' +
            (hint ? '<span class="hint">' + hint + '</span>' : '') + '</div>';
    }
    function textField(label, path, ph, hint) {
        return '<div class="field"><label>' + label + '</label><input class="inp" data-text="' + path +
               '" value="' + esc(getP(path) || '') + '" placeholder="' + esc(ph || '') + '">' +
               (hint ? '<span class="hint">' + hint + '</span>' : '') + '</div>';
    }
    /* Заголовок окна выбора: подпись поля без «(необязательно)» и разметки */
    function pickTitle(label) {
        return String(label || '').replace(/<[^>]*>/g, '').replace(/\s*\(необязательно\)\s*/i, '').trim();
    }
    function entInline(path, doms, ttl) {
        var id = getP(path), e = id ? entInfo(id) : null;
        var cls = !id ? ' empty' : ((!e || e.na || !e.known) ? ' bad' : '');
        return '<button class="ent' + cls + '" data-pick="' + path + '" data-doms="' + (doms || '') + '" data-ttl="' + esc(pickTitle(ttl)) + '">' +
            '<span class="d ' + (!id ? '' : ((e.na || !e.known) ? 'na' : (e.on ? 'on' : ''))) + '"></span>' +
            '<span class="tx"><b>' + (id ? esc(e && e.known ? e.name : 'не найдена') : 'выбрать…') + '</b>' +
            (id ? '<code>' + esc(id) + '</code>' : '') + '</span></button>';
    }
    function listField(path, entKey, doms, addLbl, entKey2, doms2) {
        var L = getP(path) || [], h = '<div class="field">';
        L.forEach(function (r, i) {
            h += '<div class="lrow"><input class="inp" data-text="' + path + '.' + i + '.name" value="' + esc(r.name) + '" placeholder="Имя">' +
                 entInline(path + '.' + i + '.' + entKey, doms, (r.name || 'Строка ' + (i + 1))) +
                 '<button class="x" data-del="' + path + '.' + i + '" title="Удалить">✕</button></div>';
            if (entKey2) h += '<div class="lrow" style="padding-left:calc(34% + 6px)">' + entInline(path + '.' + i + '.' + entKey2, doms2, (r.name || 'Строка ' + (i + 1)) + ' · второе устройство') + '<span style="width:28px"></span></div>';
        });
        h += '<button class="btn sm" data-add="' + path + '">' + addLbl + '</button></div>';
        return h;
    }
    /* Комнаты пылесоса, которые можно назначить ячейке: с кнопкой или с номером */
    function vacRoomsUsable(c) {
        return ((c.vacuum || {}).rooms || []).filter(function (r) { return r.script || r.button || +r.segment > 0; });
    }
    /* Список комнат: подпись на панели · номер на карте · имя на карте (+ старая кнопка) */
    function vacRoomsField() {
        var L = getP('vacuum.rooms') || [], h = '<div class="field">';
        L.forEach(function (r, i) {
            var p = 'vacuum.rooms.' + i;
            // Строка 1: подпись + скрипт уборки (тот же, что для Алисы)
            h += '<div class="lrow"><input class="inp" data-text="' + p + '.name" value="' + esc(r.name) + '" placeholder="Подпись">' +
                 entInline(p + '.script', 'script', (r.name || 'Комната ' + (i + 1)) + ' · скрипт уборки') +
                 '<button class="x" data-del="' + p + '" title="Удалить">✕</button></div>';
            // Строка 2: номер (из скрипта сам) и имя на карте (для «сейчас убирает»)
            h += '<div class="lrow" style="padding-left:calc(34% + 6px);margin-bottom:6px">' +
                 '<input class="inp" style="flex:0 0 64px" inputmode="numeric" data-seg="' + p + '.segment" value="' + esc(r.segment || '') + '" placeholder="№" title="Номер комнаты на карте — берётся из скрипта">' +
                 '<input class="inp" style="flex:1 1 auto" data-text="' + p + '.map" value="' + esc(r.map || '') + '" placeholder="Имя на карте" title="Как в приложении Roborock">' +
                 '<span style="width:28px"></span></div>';
            if (r.script && !r.segment) h += '<div class="hint" style="padding-left:6px;color:var(--danger)">В скрипте не найден номер комнаты (app_segment_clean) — в «Пуск» нескольких комнат она не попадёт.</div>';
            if (r.button) h += '<div class="hint" style="padding-left:6px">Старая кнопка: ' + esc(r.button) + ' — замените на скрипт.</div>';
        });
        h += '<button class="btn sm" data-add="vacuum.rooms">+ комната</button></div>';
        return h;
    }
    function head(h, lead) { return '<div><h3>' + h + '</h3>' + (lead ? '<p class="lead">' + lead + '</p>' : '') + '</div>'; }
    function card(t, inner) { return '<div class="card"><div class="ct">' + t + '</div>' + inner + '</div>'; }

    function renderInspector() {
        var host = $('scInsp'), foot = $('scInspFoot');
        if (!host || !M()) return;
        var c = M(), s = sel.screen, el = sel.el, h = '', f = '';
        if (s.charAt(0) === 't') {
            var i = +s.slice(1), t = c.tiles[i] || { quick: [] }, P = 'tiles.' + i;
            if (el.charAt(0) === 'q') {
                var j = +el.slice(1), Q = P + '.quick.' + j;
                // Ячейки 1–3 есть всегда: дописываем пустые, чтобы в массиве не было дыр
                if (c.tiles[i]) { t.quick = t.quick || []; while (t.quick.length <= j) t.quick.push({}); }
                var q = (t.quick || [])[j] || {};
                var vrooms = vacRoomsUsable(c);
                var mine = String(t.name || '').trim().toLowerCase();
                var roomBtns = vrooms.map(function (r, k) {
                    var on = r.script ? q.entity === r.script : r.button ? q.entity === r.button : (qSeg(q) === +r.segment && !isSeg(q.entity)), same = String(r.name || '').trim().toLowerCase() === mine;
                    return '<button class="' + (on ? 'on' : '') + '" data-qroom="' + k + '">' + esc(r.name || r.button) + (same && !on ? ' ★' : '') + '</button>';
                }).join('');
                h = head('Ячейка ' + (j + 1) + ' · ' + esc(t.name), 'Кнопка нижней панели. Тап — вкл/выкл; сцена, скрипт и уборка — запуск.')
                    + card('Уборка комнаты пылесосом', vrooms.length
                        ? '<div class="radio">' + roomBtns + '</div><span class="hint">Тап по ячейке на панели — пылесос убирает эту комнату.' + (roomBtns.indexOf('★') >= 0 ? ' ★ — комната с тем же названием, что и экран.' : '') + '</span>'
                        : '<div class="note">Комнат пылесоса пока нет. Откройте экран пылесоса (Коридор) → блок пылесоса → «Найти комнаты в HA».</div>')
                    + entField('Или устройство Home Assistant', Q + '.entity', 'light,switch,fan,vacuum,scene,script,button', 'Свет, розетка, сцена, скрипт… Недоступное устройство показывается серой плиткой.')
                    + (/^vacuum\./.test(q.entity || '') && !qSeg(q) ? '<div class="field"><label>Что делает кнопка</label><div class="radio">' +
                        [['', 'Пуск / стоп'], ['dock', 'Домой'], ['pause', 'Пауза / продолжить']].map(function (a) {
                            return '<button class="' + ((q.action || '') === a[0] ? 'on' : '') + '" data-qact="' + a[0] + '">' + a[1] + '</button>';
                        }).join('') + '</div><span class="hint">На экране пылесоса (Коридор) кнопки «Домой», «Пауза» и «Стоп» появляются сами по состоянию пылесоса.</span></div>' : '')
                    + (q.entity ? textField('Подпись', Q + '.name', (entInfo(q.entity).name) || '', 'Пусто — подпись по типу: «Свет», «Пылесос», «Уборка».')
                        + '<div class="field"><label>Значок</label><div class="icons">' +
                        QUICK_ICONS.map(function (x) {
                            return '<button class="' + (quickIconOf(q) === x[0] ? 'on' : '') + '" data-icon="' + Q + '.icon" data-v="' + x[0] + '" title="' + x[1] + '">' +
                                   '<svg viewBox="0 0 24 24"><use href="#q-' + x[0] + '"/></svg><small>' + x[1] + '</small></button>';
                        }).join('') + '</div></div>' : '');
                f = q.entity ? '<button class="btn sm danger" data-clearq="' + Q + '">Очистить ячейку</button>' : '';
            } else if (el === 'dial' || el === 'modes') {
                var own = ownLocked(t);
                h = head('Термостат комнаты', 'Чем управляет дуга на этом экране.')
                    + '<div class="field"><label>Источник</label>' + (own
                        ? '<div class="note">Свой: панель регулирует по датчику SHT41 и реле. Этот экран есть всегда и не удаляется.</div>'
                        : '<div class="radio">' +
                          '<button class="' + (!t.climate ? 'on' : '') + '" data-src="own">Свой (SHT41 + реле)</button>' +
                          '<button class="' + (t.climate ? 'on' : '') + '" data-src="ha">Термостат из HA</button></div>')
                    + (own ? '<div class="note">Гистерезис, пределы и расписание — в <b>Настройки → Термостат</b>.</div>'
                        : t.climate ? entField('climate.*', P + '.climate', 'climate')
                        : '<div class="note">Панель сама регулирует по своему датчику и реле. Гистерезис, пределы и расписание — в <b>Настройки → Термостат</b>.</div>')
                    + (el === 'modes' ? '<div class="note">Режимы на экране: Ручной / Авто / Эко. Включение и выключение термостата — только из HA и веба.</div>' : '');
                f = '<button class="btn sm" data-open-set="therm">Параметры регулятора →</button><button class="btn sm" data-open-set="sched">Расписание →</button>';
            } else if (el === 'btns') {
                h = head('Кнопки уборки', 'Их набор панель меняет сама по состоянию пылесоса — назначать их не нужно.')
                    + '<div class="note"><b>На базе:</b> «Домой» (неактивна — он уже дома) и «Пуск» / «Убрать везде».<br>' +
                      '<b>Во время уборки:</b> «Пауза», «Домой», «Стоп»; на паузе — «Продолжить».<br>' +
                      '<b>Не на базе и не убирает</b> (застрял, ошибка): «Домой» активна.</div>'
                    + '<div class="note">Нужна «Пауза» или «Домой» на нижней панели любого экрана — выберите в ячейке пылесос (vacuum.…) и в «Что делает кнопка» — «Домой» или «Пауза / продолжить».</div>';
            } else if (el === 'vac' || el === 'rooms') {
                h = head('Пылесос', 'Комнаты — с карты Roborock: «Найти комнаты в HA». «Пуск» без выбора = уборка везде.')
                    + entField('Пылесос', 'vacuum.entity', 'vacuum')
                    + card('Комнаты уборки (до 7)', vacRoomsField())
                    + '<div class="note">Номер — комната на карте пылесоса; уборка одной или нескольких комнат — одной командой app_segment_clean. «Имя на карте» — как в приложении Roborock: по нему панель узнаёт, где пылесос сейчас.</div>'
                    + entField('Текущая комната (необязательно)', 'vacuum.currentRoom', 'sensor', 'Датчик …_current_room: на экране «сейчас» — зелёная, «готово» — ✓, «в очереди» — синяя.')
                    + entField('Статус (необязательно)', 'vacuum.status', 'sensor', 'Подробный статус (…_status). Нужен, если vacuum.* в HA показывает «unknown».')
                    + entField('Заряд (необязательно)', 'vacuum.battery', 'sensor', 'Датчик заряда, если у vacuum.* нет атрибута battery_level.')
                    + entField('Время уборки (необязательно)', 'vacuum.cleanTime', 'sensor', 'Чип «18 мин» под статусом (…_cleaning_time).')
                    + entField('Площадь уборки (необязательно)', 'vacuum.cleanArea', 'sensor', 'Чип «12 м²» под статусом (…_cleaning_area).');
                f = '<button class="btn sm" data-find-vac>Найти комнаты в HA</button>';
            } else if (el === 'wifi' || el === 'shield') {
                h = head('Шапка', 'Общая для всех экранов.')
                    + entField('Улица (weather.* или sensor.*)', 'status.outdoor', 'weather,sensor')
                    + entField('Котёл — значок в шапке', 'status.boiler', 'switch,binary_sensor', 'Тап по котлу открывает окно «Отопление».')
                    + '<div class="note">Щит: зелёный — всё в норме, оранжевый — защита отключена, красный — тревога. Тап открывает окно «Безопасность».</div>';
                f = '<button class="btn sm" data-go="heat">Окно «Отопление» →</button><button class="btn sm" data-go="sec">Окно «Безопасность» →</button>';
            } else {
                var ownT = ownLocked(t);
                // У экрана панельного термостата имя берётся из «Отображаемого имени»
                // панели (Настройки → Система) — второго источника имени не заводим.
                h = head('Экран «' + esc(isOwnThermostat(t) && M().name ? M().name : t.name) + '»',
                         'Страница главного экрана. Нажмите на элемент превью, чтобы настроить его.')
                    + (isOwnThermostat(t)
                        ? '<div class="field"><label>Название в шапке</label><div class="note">Берётся из «Отображаемого имени» панели: <b>Настройки → Система</b>.</div></div>'
                        : textField('Название в шапке', P + '.name', 'Кухня'))
                    + '<div class="field"><label>Тип экрана</label>' + (ownT
                        ? '<div class="note">Экран панельного термостата: тип менять нельзя, удалить тоже. Термостаты из HA — отдельными экранами.</div>'
                        : '<div class="radio">' +
                          '<button class="' + (t.type === 'thermostat' ? 'on' : '') + '" data-type="thermostat">Термостат</button>' +
                          '<button class="' + (t.type === 'vacuum' ? 'on' : '') + '" data-type="vacuum">Пылесос</button></div>') + '</div>'
                    + '<label class="tgl"><input type="checkbox" data-start ' + (c.startTile === i ? 'checked' : '') + '> Стартовый: панель открывается на нём и возвращается сюда в дежурном режиме</label>'
                    + '<div class="hint">Возврат включается на самой панели: шторка → «Возврат на стартовый экран».</div>'
                    + card('Что на экране', '<div class="radio">' + (t.type === 'vacuum' ? '<button data-el="vac">Пылесос</button>' : '<button data-el="dial">Дуга термостата</button>') +
                        [0, 1, 2].map(function (k) { var q = (t.quick || [])[k] || {}; return '<button data-el="q' + k + '">Ячейка ' + (k + 1) + (q.entity ? ' · ' + esc(q.name || q.entity.split('.')[0]) : ' · пусто') + '</button>'; }).join('') +
                        '<button data-el="wifi">Шапка</button></div>');
                // Перетаскивание в ленте с телефона не работает (HTML5 DnD без touch) — дублируем кнопками
                f = '<button class="btn sm" data-move="-1" title="Раньше при свайпе"' + (i === 0 ? ' disabled' : '') + '>← Левее</button>' +
                    '<button class="btn sm" data-move="1" title="Позже при свайпе"' + (i >= c.tiles.length - 1 ? ' disabled' : '') + '>Правее →</button>' +
                    '<button class="btn sm" data-dup>Дублировать</button><button class="btn sm danger" data-deltile ' +
                    ((c.tiles.length < 2 || ownT) ? 'disabled' : '') + '>Удалить экран</button>';
            }
        } else if (s === 'sec') {
            var SF = c.safety || {}, mz = /^sz(\d+)$/.exec(el), mv = /^sv(\d+)$/.exec(el);
            if (mz && (SF.zones || [])[+mz[1]]) {
                var zi = +mz[1], ZP = 'safety.zones.' + zi;
                h = head('Зона защиты · ' + esc(SF.zones[zi].name || 'Зона ' + (zi + 1)), 'Один датчик протечки. Выключатель мониторинга — по желанию.')
                    + textField('Название на панели', ZP + '.name', 'Кухня')
                    + entField('Датчик протечки', ZP + '.entity', 'binary_sensor', 'Включён (on) — протечка: зона краснеет, в шапке тревога «Протечка: …».')
                    + entField('Мониторинг (необязательно)', ZP + '.toggle', 'switch', 'Если задан — тап по зоне на панели включает/выключает его; выключен — зона серая «выкл».');
                f = '<button class="btn sm" data-el="window">‹ Всё окно</button><button class="btn sm danger" data-del="safety.zones.' + zi + '">Удалить зону</button>';
            } else if (mv && (SF.valves || [])[+mv[1]]) {
                var vi = +mv[1], VP = 'safety.valves.' + vi;
                h = head('Кран · ' + esc(SF.valves[vi].name || 'Кран'), 'Привод крана — switch в Home Assistant.')
                    + textField('Название на панели', VP + '.name', 'Ввод')
                    + entField('Привод крана', VP + '.entity', 'switch', 'Включён (on) — кран открыт. После протечки «Открыть воду» на панели (удержание 2 с) включает его.');
                f = '<button class="btn sm" data-el="window">‹ Всё окно</button><button class="btn sm danger" data-del="safety.valves.' + vi + '">Удалить кран</button>';
            } else if (el === 'air') {
                h = head('Воздух', 'Датчики угарного газа и метана.')
                    + entField('Угарный газ, ppm', 'safety.coLevel', 'sensor')
                    + entField('Угарный газ, статус', 'safety.coStatus', 'sensor', 'Любое значение, кроме «БЕЗОПАСНО», и уровень от 50 ppm — тревога.')
                    + entField('Метан, %', 'safety.gasLevel', 'sensor')
                    + entField('Метан, тревога', 'safety.gasAlarm', 'binary_sensor', 'Включён (on) — тревога «Утечка газа».');
                f = '<button class="btn sm" data-el="window">‹ Всё окно</button>';
            } else if (el === 'reset') {
                h = head('Сброс тревоги', 'Кнопка в карточке «Вода».')
                    + entField('Кнопка сброса (button)', 'safety.reset', 'button', 'Её же нажимает «Открыть воду» перед открытием кранов.');
                f = '<button class="btn sm" data-el="window">‹ Всё окно</button>';
            } else {
                var zl = (SF.zones || []).map(function (z, k) { return '<button data-el="sz' + k + '">' + esc(z.name || 'Зона ' + (k + 1)) + (z.entity ? '' : ' · нет датчика') + '</button>'; }).join('');
                var vl = (SF.valves || []).map(function (x, k) { return '<button data-el="sv' + k + '">' + esc(x.name || 'Кран') + '</button>'; }).join('');
                h = head('Окно «Безопасность»', 'Нажмите на блок в превью (зону, кран, «Воздух», «Сброс тревоги»), чтобы назначить ему датчик. «+ зона» и «+ кран» — добавить.')
                    + card('Зоны (до ' + SEC_ZONES + ')', '<div class="radio">' + zl + ((SF.zones || []).length < SEC_ZONES ? '<button data-add-el="szAdd">+ зона</button>' : '') + '</div>')
                    + card('Краны (до ' + SEC_VALVES + ')', '<div class="radio">' + vl + ((SF.valves || []).length < SEC_VALVES ? '<button data-add-el="svAdd">+ кран</button>' : '') + '</div>')
                    + card('Остальное', '<div class="radio"><button data-el="air">Воздух</button><button data-el="reset">Сброс тревоги</button></div>');
            }
        } else if (s === 'wx') {
            h = head('Окно «Погода»', 'Открывается тапом по значку погоды в левой колонке дайяла.')
                + entField('Улица (weather.* или sensor.*)', 'status.outdoor', 'weather,sensor',
                    'weather.* даёт значок и прогноз (weather.get_forecasts); sensor.* — только температуру.')
                + '<div class="note">Почасовой и недельный прогноз в превью — <b>пример</b>: в веб-API прогноза нет, его приносит HA на панель.</div>';
        } else if (s === 'heat') {
            var HT = c.heating || {}, mh = /^hz(\d+)$/.exec(el);
            if (mh && (HT.zones || [])[+mh[1]]) {
                var hi = +mh[1], HP = 'heating.zones.' + hi;
                h = head('Зона отопления · ' + esc(HT.zones[hi].name || 'Зона ' + (hi + 1)), 'Строка в окне «Отопление».')
                    + textField('Название на панели', HP + '.name', 'Спальня')
                    + entField('Греет сейчас', HP + '.entity', 'binary_sensor,switch', 'Включён (on) — зона запрашивает тепло: точка и «греет».')
                    + entField('Выключатель зоны (необязательно)', HP + '.toggle', 'switch', 'Переключатель в строке — термостат зоны вкл/выкл.');
                f = '<button class="btn sm" data-el="window">‹ Всё окно</button><button class="btn sm danger" data-del="heating.zones.' + hi + '">Удалить зону</button>';
            } else if (el === 'boiler' || el === 'mode') {
                h = head('Котёл', 'Верхняя карточка окна.')
                    + entField('Котёл', 'status.boiler', 'switch,binary_sensor', 'Он же — значок котла в шапке.')
                    + entField('Режим котла (select)', 'heating.mode', 'select');
                f = '<button class="btn sm" data-el="window">‹ Всё окно</button>';
            } else {
                var hl = (HT.zones || []).map(function (z, k) { return '<button data-el="hz' + k + '">' + esc(z.name || 'Зона ' + (k + 1)) + (z.entity ? '' : ' · нет датчика') + '</button>'; }).join('');
                h = head('Окно «Отопление»', 'Нажмите на котёл или зону в превью, чтобы назначить датчики. «+ зона» — добавить.')
                    + card('Котёл', '<div class="radio"><button data-el="boiler">Котёл и режим</button></div>')
                    + card('Зоны (до ' + HEAT_ZONES + ')', '<div class="radio">' + hl + ((HT.zones || []).length < HEAT_ZONES ? '<button data-add-el="hzAdd">+ зона</button>' : '') + '</div>')
                    + '<div class="note">На самой панели окна «Отопление» пока нет: эти настройки сохраняются, но экран для них ещё не сделан.</div>';
            }
        } else {
            h = head('Шторка', 'Свайп вниз от шапки: сеть, яркость, дежурный режим, листание.')
                + '<div class="note">Яркость, таймер дежурного режима, листание и «Возврат на стартовый экран» задаются прямо на панели (свайп вниз от шапки) и сохраняются в ней.</div>';
        }
        host.innerHTML = h;
        foot.innerHTML = f;
        bindInspector();
        sheetTitle();
    }

    function bindInspector() {
        var root = $('scInsp') ? $('scInsp').parentElement : null;
        if (!root) return;
        function each(sel2, fn) { var a = root.querySelectorAll(sel2); for (var i = 0; i < a.length; i++) fn(a[i]); }
        each('[data-pick]', function (b) { b.onclick = function () { openPicker(b.getAttribute('data-pick'), b.getAttribute('data-doms'), b.getAttribute('data-ttl')); }; });
        each('[data-text]', function (inp) {
            // Каждый символ сразу в модель (без перерисовки): иначе фоновая отрисовка
            // по опросу прибора возвращала в поле старое значение посреди ввода.
            // Превью и список экранов обновляются на лету; поле и панель свойств не
            // перерисовываем. По change (уход из поля) тоже не перерисовываем: иначе
            // превью менялось прямо под курсором и первый клик по нему терялся.
            inp.oninput = function () {
                setPQuiet(inp.getAttribute('data-text'), inp.value);
                renderStrip(); renderStage();
            };
            inp.onchange = function () { setPQuiet(inp.getAttribute('data-text'), inp.value); updateTop(); };
        });
        each('[data-seg]', function (inp) {
            inp.onchange = function () {
                var n = parseInt(inp.value, 10);
                setPQuiet(inp.getAttribute('data-seg'), n > 0 && n < 256 ? n : undefined);
                updateTop();
            };
        });
        each('[data-icon]', function (b) { b.onclick = function () { setP(b.getAttribute('data-icon'), b.getAttribute('data-v')); }; });
        each('[data-del]', function (b) {
            b.onclick = function () {
                var p = b.getAttribute('data-del').split('.'), i = +p.pop();
                getP(p.join('.')).splice(i, 1); dirty = true;
                if (/^(sz|sv|hz)\d+$/.test(sel.el)) sel.el = 'window';   // удалили выбранный блок
                renderAll();
            };
        });
        each('[data-add]', function (b) {
            b.onclick = function () {
                var path = b.getAttribute('data-add'), L = getP(path);
                if (path === 'vacuum.rooms' && L.length >= 7) { NW.toast('Комнат уборки не больше 7'); return; }
                L.push({ name: '' }); dirty = true; renderAll();
            };
        });
        each('[data-el]', function (b) { b.onclick = function () { sel.el = b.getAttribute('data-el'); renderAll(); }; });
        each('[data-add-el]', function (b) { b.onclick = function () { sel.el = ADDERS[b.getAttribute('data-add-el')](); renderAll(); }; });
        each('[data-qact]', function (b) {
            b.onclick = function () {
                var m = /^q(\d)$/.exec(sel.el), ti = +sel.screen.slice(1);
                if (!m) return;
                var cell = M().tiles[ti].quick[+m[1]], a = b.getAttribute('data-qact');
                if (a) cell.action = a; else delete cell.action;
                dirty = true; renderAll();
            };
        });
        each('[data-qroom]', function (b) {
            b.onclick = function () {
                // Ячейка «Уборка <комнаты>»: кнопка сегмента + понятная подпись и значок
                var r = vacRoomsUsable(M())[+b.getAttribute('data-qroom')];
                var m = /^q(\d)$/.exec(sel.el), ti = +sel.screen.slice(1), V = M().vacuum || {};
                if (!r || !m) return;
                // Комната с номером (Roborock) — пылесос + «seg:N»; без номера — её кнопка
                M().tiles[ti].quick[+m[1]] = r.script ? { entity: r.script, name: 'Уборка', icon: 'vac' }
                    : (+r.segment > 0 && V.entity)
                    ? { entity: V.entity, action: 'seg:' + r.segment, name: 'Уборка', icon: 'vac' }
                    : { entity: r.button, name: 'Уборка', icon: 'vac' };
                dirty = true; renderAll();
            };
        });
        each('[data-go]', function (b) { b.onclick = function () { sel = { screen: b.getAttribute('data-go'), el: 'window' }; renderAll(); }; });
        each('[data-open-set]', function (b) { b.onclick = function () { NW.openSettings(b.getAttribute('data-open-set')); }; });
        each('[data-clearq]', function (b) { b.onclick = function () { setP(b.getAttribute('data-clearq'), {}); }; });
        each('[data-src]', function (b) {
            b.onclick = function () {
                var ti = +sel.screen.slice(1);
                if (b.getAttribute('data-src') === 'own') setP('tiles.' + ti + '.climate', '');
                else openPicker('tiles.' + ti + '.climate', 'climate');
            };
        });
        each('[data-type]', function (b) {
            b.onclick = function () {
                var ti = +sel.screen.slice(1);
                if (ownLocked(M().tiles[ti])) return;
                setP('tiles.' + ti + '.type', b.getAttribute('data-type'));
            };
        });
        var st = root.querySelector('[data-start]');
        if (st) st.onchange = function () { M().startTile = +sel.screen.slice(1); dirty = true; renderAll(); };
        each('[data-move]', function (b) {
            b.onclick = function () { var ti = +sel.screen.slice(1); moveTile(ti, ti + (+b.getAttribute('data-move'))); };
        });
        var dup = root.querySelector('[data-dup]');
        if (dup) dup.onclick = function () {
            var ti = +sel.screen.slice(1);
            var copy = JSON.parse(JSON.stringify(M().tiles[ti]));
            copy.name += ' (копия)';
            M().tiles.splice(ti + 1, 0, copy);
            if (M().startTile > ti) M().startTile++;       // стартовый правее копии сдвинулся
            sel = { screen: 't' + (ti + 1), el: 'tile' };
            dirty = true; renderAll();
        };
        var del = root.querySelector('[data-deltile]');
        if (del) del.onclick = function () {
            var ti = +sel.screen.slice(1);
            if (ownLocked(M().tiles[ti])) { NW.toast('Экран панельного термостата удалить нельзя'); return; }
            M().tiles.splice(ti, 1);
            if (M().startTile > ti) M().startTile--;       // стартовый правее удалённого сдвинулся
            if (M().startTile >= M().tiles.length) M().startTile = Math.max(0, M().tiles.length - 1);
            sel = { screen: 't0', el: 'tile' };
            dirty = true; renderAll();
        };
        var fv = root.querySelector('[data-find-vac]');
        if (fv) fv.onclick = findVacuum;
    }

    /* ===================== Окно выбора сущности ===================== */

    var pickPath = null, pickDoms = [], pickDom = '';

    function openPicker(path, doms, ttl) {
        pickPath = path;
        // В заголовке — что именно выбираем и что выбрано сейчас: фон размыт,
        // а отвлёкшись, иначе не понять, какое поле заполняешь
        var t = $('pickTtl'), cur = getP(path);
        var hh = document.querySelector('#scInsp h3'), blk = hh ? hh.textContent.trim() : '';
        if (t) {
            // «Пылесос · Статус»; без подписи поля — хотя бы блок
            var what = [blk, ttl].filter(function (x) { return !!x; }).join(' · ');
            t.textContent = what ? 'Выбор: ' + what : 'Выбор устройства';
            var sub = document.createElement('small');
            sub.className = 'pcur';
            sub.textContent = cur ? 'сейчас: ' + cur : 'сейчас не выбрано';
            t.appendChild(sub);
        }
        pickDoms = (doms || '').split(',').filter(function (d) { return !!d; });
        pickDom = '';
        var s = $('pSearch'); if (s) s.value = '';
        // Нужные домены (climate для термостата и т.д.) — лёгким запросом, список
        // комнат/площадок — полным импортом в фоне, он пикеру не обязателен.
        if (pickDoms.length) loadDoms(pickDoms);   // список нужных доменов — сразу
        if (!haveAll) loadAll();                    // комнаты/площадки — в фоне
        renderPicker();
        NW.openModal('pick');
        if (s) setTimeout(function () { s.focus(); }, 30);
    }

    function renderPicker() {
        var dom = $('pDom'), list = $('pList');
        if (!dom || !list) return;
        var opts = [''].concat(pickDoms);
        var hd = '';
        opts.forEach(function (d) {
            hd += '<button class="' + (d === pickDom ? 'on' : '') + '" data-d="' + d + '">' + (d || 'Все подходящие') + '</button>';
        });
        dom.innerHTML = hd;
        var db = dom.querySelectorAll('button');
        for (var i = 0; i < db.length; i++) db[i].onclick = (function (b) { return function () { pickDom = b.getAttribute('data-d'); renderPicker(); }; })(db[i]);

        var q = ($('pSearch') && $('pSearch').value || '').trim().toLowerCase();
        var used = {};
        usedEntities().forEach(function (u) { used[u.id] = 1; });

        var src = ALL.length ? ALL : Object.keys(ALLMAP).map(function (id) { return { entity: id, name: ALLMAP[id] }; });
        var L = [];
        for (var k = 0; k < src.length; k++) {
            var e = src[k];
            var d = e.entity.split('.')[0];
            if (pickDom ? d !== pickDom : (pickDoms.length && pickDoms.indexOf(d) < 0)) continue;
            if (q && (String(e.name || '') + ' ' + e.entity + ' ' + (AREA[e.entity] || '')).toLowerCase().indexOf(q) < 0) continue;
            L.push(e);
            if (L.length >= 400) break;
        }
        var out = [];
        for (var m = 0; m < L.length; m++) {
            var en = L[m], info = entInfo(en.entity);
            out.push('<button class="pitem' + (used[en.entity] ? ' used' : '') + '" data-id="' + esc(en.entity) + '" data-name="' + esc(en.name || '') + '">' +
                '<span class="d ' + ((info.na || !info.known) ? 'na' : (info.on ? 'on' : '')) + '"></span>' +
                '<span class="tx"><b>' + esc(en.name || en.entity) + '</b><code>' + esc(en.entity) + '</code></span>' +
                '<span class="ar">' + esc(AREA[en.entity] || '') + '</span>' +
                '<span class="st">' + esc(info.st) + '</span></button>');
        }
        var domsOk = pickDoms.length ? pickDoms.every(function (d) { return !!HAVEDOM[d]; }) : haveAll;
        var busy = pickDoms.length ? !!loadingDoms : loadingAll;
        var hint = domsOk ? 'Ничего не найдено'
            : busy ? 'Запрашиваю список у Home Assistant…'
            : ALL_ERR ? 'Не удалось получить список из Home Assistant: ' + esc(ALL_ERR) +
                        '<br><span style="opacity:.7">Проверьте адрес и токен (Настройки → Home Assistant → «Проверить связь»).</span>'
            : 'Список сущностей ещё не получен — проверьте связь с Home Assistant';
        var retry = (domsOk || busy) ? ''
            : '<div style="margin-top:10px"><button class="btn sm" type="button" id="pRetry">Повторить</button></div>';
        list.innerHTML = out.length ? out.join('') : '<div class="hint" style="padding:16px">' + hint + retry + '</div>';
        var rb = $('pRetry');
        if (rb) rb.onclick = function () {
            ALL_ERR = '';
            if (pickDoms.length) loadDoms(pickDoms, true); else loadAll(true);
            renderPicker();
        };
        var pb = list.querySelectorAll('.pitem');
        for (var n = 0; n < pb.length; n++) {
            pb[n].onclick = (function (b) {
                return function () {
                    var id = b.getAttribute('data-id'), nm = b.getAttribute('data-name') || '';
                    // Имя экрана HA-термостата берём из HA, пока оно пустое/шаблонное:
                    // на панели в шапке как раз оно, а «Комната» в шапке бесполезна
                    var m = /^tiles\.(\d+)\.climate$/.exec(pickPath);
                    if (m && nm) {
                        var t = (M().tiles || [])[+m[1]];
                        if (t && (!String(t.name || '').trim() || t.name === 'Новая комната' || t.name === 'Комната')) t.name = nm;
                    }
                    // Ячейка нижней панели: пустую подпись заполняем именем из HA (прошивка
                    // имён HA не знает); кнопке сегмента — «Уборка» и значок пылесоса
                    var mq = /^tiles\.(\d+)\.quick\.(\d)\.entity$/.exec(pickPath);
                    if (mq) {
                        var cell = M().tiles[+mq[1]].quick[+mq[2]] || {};
                        if (/^button\..*_segment_\d+$/.test(id)) { if (!cell.name) cell.name = 'Уборка'; cell.icon = 'vac'; }
                        else if (!String(cell.name || '').trim() && nm) cell.name = nm;
                    }
                    NW.closeModal('pick');
                    setP(pickPath, id);
                    var mr = /^vacuum\.rooms\.(\d+)\.script$/.exec(pickPath);
                    if (mr && id) {
                        var room = M().vacuum.rooms[+mr[1]];
                        scriptSegs([id]).then(function (s) {
                            // Номер не прочитан — прежний не стираем: без номера и без скрипта
                            // (старая прошивка скрипты не знает) комната при сохранении пропадала
                            if (s[id]) { room.segment = s[id]; NW.toast('Номер комнаты из скрипта: ' + s[id]); }
                            else NW.toast('В скрипте не найден номер комнаты (app_segment_clean) — проверьте № вручную');
                            if (!String(room.name || '').trim() && nm) room.name = nm.replace(/^пропылесосить\s+/i, '');
                            dirty = true; renderAll();
                        }).catch(fail);
                    }
                };
            })(pb[n]);
        }
    }

    /* ===================== Пылесос: найти сегменты ===================== */

    /* Номера комнат из скриптов уборки (через прибор: HA config/script) → {id: номер} */
    function scriptSegs(ids) {
        return fetch('/api/panel/script-seg', { method: 'POST', headers: { 'Content-Type': 'application/json' },
                                               body: JSON.stringify({ ids: ids }) })
            .then(function (r) {
                return r.text().then(function (t) {
                    var d = {};
                    try { d = t ? JSON.parse(t) : {}; } catch (e) { d = {}; }
                    if (!r.ok || d.error) throw new Error(d.error || ('ошибка ' + r.status));
                    return d;
                });
            });
    }

    /* Подписи по умолчанию для типовых имён комнат на карте Roborock */
    var ROOM_RU = { hall: 'Коридор', corridor: 'Коридор', hallway: 'Коридор', kitchen: 'Кухня',
                    bedroom: 'Спальня', bathroom: 'Ванная', bath: 'Ванная', wc: 'Туалет', toilet: 'Туалет',
                    livingroom: 'Гостиная', 'living room': 'Гостиная', study: 'Кабинет', office: 'Кабинет',
                    balcony: 'Балкон', dining: 'Столовая', 'dining room': 'Столовая' };
    function roomRu(n) { return ROOM_RU[String(n || '').trim().toLowerCase()] || n; }

    /* Комнаты с карты Roborock (сервис roborock.get_maps через прибор). Подписи уже
       настроенных комнат сохраняются (по номеру или имени на карте); ячейки «Уборка»
       со старыми кнопками сегментов переводятся на пылесос + номер по совпадению подписи. */
    function findVacuum() {
        var c = M();
        c.vacuum = c.vacuum || { rooms: [] };
        var ent = c.vacuum.entity || '';
        if (!/^vacuum\./.test(ent)) { findVacuumButtons(); return; }
        NW.toast('Запрашиваю карту пылесоса…');
        fetch('/api/panel/vac-rooms', { method: 'POST', headers: { 'Content-Type': 'application/json' },
                                        body: JSON.stringify({ entity: ent }) })
            .then(function (r) {
                return r.text().then(function (t) {
                    var d = {};
                    try { d = t ? JSON.parse(t) : {}; } catch (e) { d = {}; }
                    if (!r.ok || d.error) throw new Error(d.error || ('ошибка ' + r.status));
                    return d;
                });
            })
            .then(function (d) {
                var maps = (((d.service_response || {})[ent] || {}).maps) || [];
                var map = maps.filter(function (m) { return m.rooms && Object.keys(m.rooms).length; })[0];
                if (!map) { NW.toast('На карте пылесоса нет комнат — разметьте их в приложении Roborock'); return; }
                var old = c.vacuum.rooms || [];
                var ids = Object.keys(map.rooms).map(Number).sort(function (a, b) { return a - b; }).slice(0, 7);
                var rooms = ids.map(function (id) {
                    var mapName = map.rooms[id], prev = null;
                    old.forEach(function (o) {
                        if (!prev && ((+o.segment === id && !o.button) || (o.map && o.map.toLowerCase() === String(mapName).toLowerCase()))) prev = o;
                    });
                    var name = prev ? prev.name : roomRu(mapName);
                    // Подпись уже была у кнопочной комнаты с тем же названием — берём её
                    old.forEach(function (o) { if (!prev && o.name && o.name.toLowerCase() === String(name).toLowerCase()) name = o.name; });
                    return { name: name, segment: id, map: mapName };
                });
                // Ячейки «Уборка» со старыми кнопками: комната с той же подписью → пылесос + номер
                var moved = 0;
                (c.tiles || []).forEach(function (t) {
                    (t.quick || []).forEach(function (q, k) {
                        // Ячейки со старым пылесосом (Домой / Пауза / Пуск) — на новый
                        if (/^vacuum\./.test(q.entity || '') && q.entity !== ent) { q.entity = ent; moved++; return; }
                        if (!isSeg(q.entity)) return;
                        var o = old.filter(function (x) { return x.button === q.entity; })[0];
                        var nr = o && rooms.filter(function (x) { return x.name.toLowerCase() === String(o.name).toLowerCase(); })[0];
                        if (!nr) return;
                        t.quick[k] = { entity: ent, action: 'seg:' + nr.segment, name: q.name || 'Уборка', icon: q.icon || 'vac' };
                        moved++;
                    });
                });
                c.vacuum.rooms = rooms;
                // Скрипты уборки комнат (для Алисы): привязываем по номеру из скрипта
                APP().callList(['script']).then(function (sd) {
                    var ids = (sd.all || []).map(function (e) { return e.entity; }).slice(0, 16);
                    return ids.length ? scriptSegs(ids) : {};
                }).then(function (segs) {
                    var bound = 0;
                    Object.keys(segs).forEach(function (sid) {
                        var rr = rooms.filter(function (x) { return x.segment === segs[sid]; })[0];
                        if (rr && !rr.script) { rr.script = sid; bound++; }
                    });
                    // Ячейки «Уборка» с номером — на скрипт этой комнаты
                    (c.tiles || []).forEach(function (t) {
                        (t.quick || []).forEach(function (q, k) {
                            var sg = qSeg(q), rr = sg && rooms.filter(function (x) { return x.segment === sg && x.script; })[0];
                            if (rr && /^vacuum\./.test(q.entity || '')) t.quick[k] = { entity: rr.script, name: q.name || 'Уборка', icon: q.icon || 'vac' };
                        });
                    });
                    if (bound) { dirty = true; renderAll(); NW.toast('Скриптов комнат привязано: ' + bound); }
                }).catch(function () { /* без скриптов — остаются номера */ });
                // Датчики интеграции Roborock: sensor.<имя пылесоса>_…
                var base = 'sensor.' + ent.slice(7);
                c.vacuum.status = base + '_status';
                c.vacuum.battery = base + '_battery';
                c.vacuum.cleanTime = base + '_cleaning_time';
                c.vacuum.cleanArea = base + '_cleaning_area';
                c.vacuum.currentRoom = base + '_current_room';
                dirty = true; renderAll();
                NW.toast('Комнат: ' + rooms.length + (moved ? ', ячеек пылесоса переведено: ' + moved : '') + '. Проверьте подписи и сохраните.');
            })
            .catch(function (e) {
                // Не интеграция Roborock — прежний поиск кнопок segment_ (Xiaomi Miot)
                if (/Roborock/.test(e.message)) {
                    NW.toast(ent + ' — не интеграция Roborock: ищу кнопки сегментов. Для карты Roborock выберите её пылесос.');
                    setTimeout(findVacuumButtons, 2500);
                } else fail(e);
            });
    }

    function findVacuumButtons() {
        NW.toast('Запрашиваю Home Assistant…');
        APP().callImport().then(function (d) {
            ALL = d.all || []; ALLMAP = {}; haveAll = true; HAVEDOM = {}; HAVEENT = {};
            ALL.forEach(function (e) { ALLMAP[e.entity] = e.name || ''; HAVEENT[e.entity] = 1; });
            var c = M(), segs = [], vac = '';
            (d.all || []).forEach(function (e) {
                if (e.entity.indexOf('button.') === 0 && e.entity.indexOf('segment_') > 0) segs.push(e);
                if (!vac && e.entity.indexOf('vacuum.') === 0) vac = e.entity;
            });
            if (!segs.length) { NW.toast('Кнопок сегментов (segment_) не найдено'); return; }
            segs.sort(function (a, b) { return a.entity < b.entity ? -1 : 1; });
            c.vacuum = c.vacuum || { rooms: [] };
            c.vacuum.rooms = segs.slice(0, 7).map(function (e) {
                return { name: (e.name || '').replace(/^.*?(?:segment|сегмент)\s*/i, 'Сегмент '), button: e.entity };
            });
            if (!c.vacuum.entity && vac) c.vacuum.entity = vac;
            // Датчик заряда: sensor.<префикс кнопок сегментов>…battery… (у новых интеграций
            // заряд — отдельный датчик, а не атрибут vacuum.*)
            var base = segs[0].entity.slice(7, segs[0].entity.indexOf('_segment_'));
            (d.all || []).forEach(function (e) {
                if (!c.vacuum.battery && e.entity.indexOf('sensor.' + base) === 0 && e.entity.indexOf('battery') > 0) c.vacuum.battery = e.entity;
                if (!c.vacuum.status && e.entity === 'sensor.' + base + '_status') c.vacuum.status = e.entity;
                if (!c.vacuum.cleanTime && e.entity.indexOf('sensor.' + base) === 0 && /clean_time$/.test(e.entity)) c.vacuum.cleanTime = e.entity;
                if (!c.vacuum.cleanArea && e.entity.indexOf('sensor.' + base) === 0 && /clean_area$/.test(e.entity)) c.vacuum.cleanArea = e.entity;
            });
            dirty = true; renderAll();
            NW.toast('Найдено сегментов: ' + segs.length + '. Переименуйте и сохраните.');
        }).catch(fail);
    }

    /* ===================== Верхняя строка и общее ===================== */

    function updateTop() {
        if (!M()) return;
        var uu = {}, bad = 0;
        usedEntities().forEach(function (u) { uu[u.id] = 1; });
        var uniq = Object.keys(uu);
        if ($('scCnt')) $('scCnt').textContent = (APP().entityCount() || uniq.length) + '/' + (APP().maxEntities || MAX_ENTITIES);
        uniq.forEach(function (id) { if (isBad(id)) bad++; });
        if ($('scBad')) $('scBad').textContent = bad;
        if ($('scBadWrap')) $('scBadWrap').style.display = bad ? '' : 'none';
        if ($('scDirty')) $('scDirty').classList.toggle('on', dirty);
    }

    function renderAll() {
        if (!M()) return;
        renderStrip(); renderStage(); renderInspector(); updateTop();
    }

    /* Человек сейчас печатает в панели свойств (поле ввода в фокусе) */
    function editingInspector() {
        var a = document.activeElement, insp = $('scInsp');
        return !!(a && insp && insp.contains(a) && /^(INPUT|TEXTAREA|SELECT)$/.test(a.tagName));
    }

    /* Фоновая отрисовка (опрос состояния, ответ HA): превью и полоса обновляются,
       а панель свойств — нет, пока в ней фокус: иначе ввод сбрасывается. */
    function renderLive() {
        if (!M()) return;
        renderStrip(); renderStage();
        if (!editingInspector()) renderInspector();
        updateTop();
    }

    /* ===================== Сохранение / отмена ===================== */

    function undo() {
        if (!ORIG) return;
        replaceCfg(JSON.parse(JSON.stringify(ORIG)));
        dirty = false;
        sel = { screen: 't0', el: 'tile' };
        renderAll();
    }
    function save() {
        if (!M()) { NW.toast('Настройки ещё не загружены'); return; }
        ensureOwnScreen(M());  // экран панельного термостата уходит в конфиг всегда
        // Комната пылесоса без скрипта, номера и кнопки прибор молча отбросит — не сохраняем
        var lost = ((M().vacuum || {}).rooms || []).filter(function (x) {
            return !x.script && !(+x.segment > 0) && !x.button;
        });
        if (lost.length) {
            NW.toast('Комнаты пылесоса без скрипта и номера: ' + lost.map(function (x) { return x.name || '?'; }).join(', ') + ' — выберите скрипт уборки');
            var vt = (M().tiles || []).map(function (t) { return t.type; }).indexOf('vacuum');
            if (vt >= 0) { sel = { screen: 't' + vt, el: 'vac' }; renderAll(); }
            return;
        }
        var r;
        try { r = APP().save(); } catch (e) { fail(e); return; }
        // Сохранение не ушло (проверка не пропустила — причина уже в тосте):
        // правки остаются «не сохранено», а не делают вид, что записались
        if (!r || typeof r.then !== 'function') { updateTop(); return; }
        // Сохранённое — новая точка для «Отменить» (иначе откат шёл к виду до сохранения)
        r.then(function () { dirty = false; ORIG = JSON.parse(JSON.stringify(M())); updateTop(); })
         .catch(function (e) { fail(e); });
    }

    /* ===================== Инициализация ===================== */

    function bind() {
        if ($('scSave')) $('scSave').onclick = save;
        if ($('scUndo')) $('scUndo').onclick = undo;
        if ($('scReload')) $('scReload').onclick = reloadHa;
        if ($('scAddTh')) $('scAddTh').onclick = function () {
            var n = M().tiles.length;
            M().tiles.push({ name: 'Новая комната', type: 'thermostat', climate: '', quick: [] });
            sel = { screen: 't' + n, el: 'dial' };
            dirty = true; renderAll();
            openPicker('tiles.' + n + '.climate', 'climate');  // экран своего термостата уже есть — добавляем из HA
        };
        if ($('scAddVac')) $('scAddVac').onclick = function () {
            M().tiles.push({ name: 'Пылесос', type: 'vacuum', quick: [] });
            sel = { screen: 't' + (M().tiles.length - 1), el: 'tile' }; dirty = true; renderAll();
        };
        if ($('pSearch')) $('pSearch').oninput = renderPicker;
        if ($('pClear')) $('pClear').onclick = function () { NW.closeModal('pick'); setP(pickPath, ''); };

        window.addEventListener('resize', function () {
            fitScreen();
            if (sheetOpen && !isSheet()) setSheet(false);  // повернули/растянули до широкого — шторки нет
        });
        if ($('scSheetBar')) $('scSheetBar').onclick = function () { setSheet(!sheetOpen); };
        if ($('scSheetDim')) $('scSheetDim').onclick = function () { setSheet(false); };

        // При переключении на вкладку «Экраны» — имена сущностей, состояния и превью.
        // Список HA (тяжёлый запрос) берём по требованию, а не при каждой отрисовке.
        ['#mainTabs', '#mainTabsLand'].forEach(function (s) {
            var box = document.querySelector(s);
            if (!box) return;
            box.addEventListener('click', function (e) {
                var b = e.target && e.target.closest ? e.target.closest('[data-mt]') : null;
                if (!b || b.getAttribute('data-mt') !== 'home') return;
                loadAll(); refreshEnts(); setTimeout(fitScreen, 60);
            });
        });
    }

    document.addEventListener('DOMContentLoaded', function () {
        bind();
        // Конфигурация приходит из /api/panel асинхронно (script.js). Опрос прибора
        // здесь — только сигнал «конфиг уже в памяти»: рисуем один раз и больше на
        // него не реагируем (дальше вкладка обновляется от действий пользователя).
        var started = false;
        NW.onState(function () {
            if (started || !M()) return;
            started = true;
            ensureOwnScreen(M());
            ORIG = JSON.parse(JSON.stringify(M()));
            renderLive();   // поле, в которое уже печатают, не трогаем
            refreshEnts();  // если вкладка «Экраны» открыта сразу при загрузке
        });
    });
})();
