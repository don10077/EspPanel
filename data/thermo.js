/* thermo.js — вкладка «Термостат» веб-интерфейса панели.
 *
 * Главный экран — копия Beok (webui/thermostat/app.js): диск уставки 200×200,
 * режимы с иконками, график за сутки на canvas, четыре мини-карточки.
 * Отличия от Beok осознанные: влажность — отдельной мини-карточкой (thRhV), chip «Греет»
 * в шапке, строки #thWarn (специфика панели), без masthead (его даёт nw-core).
 *
 * Расписание и параметры живут в модалке настроек (секции sp_sched/sp_therm):
 * разметка и поведение — копия разделов Beok (modal.html, app.js fillSec/saveSec/drawList).
 *
 * Данные: состояние — /api/state (поле thermostat) через NW.onState,
 * настройки — GET/POST /api/thermostat, история — /api/thermostat/history.
 *
 * Пишем на ES5 без стрелок и шаблонных строк (Samsung Internet на SM-T285).
 */
(function () {
    'use strict';

    var API = { th: '/api/thermostat', hist: '/api/thermostat/history' };

    /* Геометрия дуги — те же числа, что в Beok app.js:139 (R=92, свип 270°) */
    var R = 92, A0 = 135, SPAN = 270, MARK_PX = 10, MARK_W = 6;
    var SNAP = 0.5;

    /* Зоны цвета по доле шкалы min..max (HSL): синий < 18, зелёный до 23,5, дальше оранжевый */
    var ZONES = [{ p: 0, d: [214, 62, 32], m: [214, 72, 48], b: [210, 85, 68] },
                 { p: 0.430, d: [214, 62, 32], m: [214, 72, 48], b: [210, 85, 68] },
                 { p: 0.430, d: [152, 60, 26], m: [152, 58, 40], b: [150, 62, 58] },
                 { p: 0.630, d: [152, 60, 26], m: [152, 58, 40], b: [150, 62, 58] },
                 { p: 0.630, d: [20, 72, 38], m: [26, 88, 48], b: [32, 95, 62] },
                 { p: 1, d: [20, 72, 38], m: [26, 88, 48], b: [32, 95, 62] }];

    var status = null;       // thermostat из /api/state
    var set = null;          // settings из /api/thermostat
    var ch = null;           // скользящие сутки для графика: {t, heatR, n, step}
    var dragging = false;
    var holdUntil = 0;       // после своей правки не перезаписываем дугу опросом
    var pendingTarget = null;
    var adjTimer = 0;
    var lastHist = 0;
    var chHover = -1;        // индекс слота под курсором, -1 — нет
    var CH_GEO = { L: 48, gw: 1, n: 288 };
    var chartSig = '', chartMin = -1;

    function $(id) { return document.getElementById(id); }
    function fail(e) { NW.toast('Ошибка: ' + (e && e.message ? e.message : e)); }
    function pad2(n) { return (n < 10 ? '0' : '') + n; }
    function clamp(v, lo, hi) { return v < lo ? lo : (v > hi ? hi : v); }
    function minT() { return set ? set.min : 5; }
    function maxT() { return set ? set.max : 35; }
    function fmt1(v) { return (Math.round(v * 10) / 10).toFixed(1).replace('.', ','); }
    function cssVar(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
    function nowHM() { var d = new Date(); return [d.getHours(), d.getMinutes()]; }
    function plural(n, f) {
        var n10 = n % 10, n100 = n % 100;
        if (n10 === 1 && n100 !== 11) return f[0];
        if (n10 >= 2 && n10 <= 4 && (n100 < 10 || n100 >= 20)) return f[1];
        return f[2];
    }
    function closestCls(node, cls) {
        while (node && node !== document) {
            if (node.classList && node.classList.contains(cls)) return true;
            node = node.parentNode;
        }
        return false;
    }

    function getJson(url) {
        return fetch(url, { cache: 'no-store' }).then(function (r) {
            if (!r.ok) throw new Error('ошибка ' + r.status);
            return r.json();
        });
    }
    function postJson(url, body) {
        return fetch(url, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) })
            .then(function (r) {
                return r.text().then(function (t) {
                    if (!r.ok) throw new Error(t || ('ошибка ' + r.status));
                    return t ? JSON.parse(t) : {};
                });
            });
    }

    /* ================================================================
       Диск уставки (порт Beok render(), app.js:157)
       ================================================================ */

    function P(a) {
        var r = a * Math.PI / 180;
        return [100 + R * Math.cos(r), 100 + R * Math.sin(r)];
    }
    function hsl(a, b, t) {
        return 'hsl(' + (a[0] + (b[0] - a[0]) * t).toFixed(0) + ',' +
            (a[1] + (b[1] - a[1]) * t).toFixed(0) + '%,' +
            (a[2] + (b[2] - a[2]) * t).toFixed(0) + '%)';
    }
    function ramp(f) {
        var i = 0;
        while (i < ZONES.length - 2 && f > ZONES[i + 1].p) i++;
        var A = ZONES[i], B = ZONES[i + 1];
        var t = B.p === A.p ? 0 : Math.max(0, Math.min(1, (f - A.p) / (B.p - A.p)));
        return {
            d: hsl(A.d, B.d, t), m: hsl(A.m, B.m, t), b: hsl(A.b, B.b, t),
            tx: hsl([A.m[0], A.m[1], A.m[2] - 8], [B.m[0], B.m[1], B.m[2] - 8], t)
        };
    }

    function shown() { return pendingTarget !== null ? pendingTarget : (status ? status.target : 22); }

    function renderDial() {
        if (!status) return;
        var tt = shown(), sp = (maxT() > minT()) ? (maxT() - minT()) : 1;
        var f = Math.max(0, Math.min(1, (tt - minT()) / sp));
        var off = status.mode === 'off';
        var c = ramp(f);

        /* Градиент натянут от начала шкалы до текущей точки */
        var q1 = P(A0), q2 = P(Math.max(A0 + SPAN * f, A0 + 14)), g = $('thArcg');
        g.setAttribute('x1', q1[0]); g.setAttribute('y1', q1[1]);
        g.setAttribute('x2', q2[0]); g.setAttribute('y2', q2[1]);
        $('thG0').setAttribute('stop-color', off ? '#c3c8d2' : c.d);
        $('thG1').setAttribute('stop-color', off ? '#b3b9c5' : c.m);
        $('thG2').setAttribute('stop-color', off ? '#a7adba' : c.b);
        $('thPrg').style.strokeDasharray = (1000 * f).toFixed(1) + ' 1000';

        var tEl = $('thTemp');
        tEl.innerHTML = fmt1(tt) + '<small>°C</small>';
        tEl.style.color = off ? 'var(--ink-3)' : c.tx;

        var k = $('thKnb');
        k.style.borderColor = off ? '#b3b9c5' : c.m;
        k.style.boxShadow = '0 3px 10px rgba(20,26,33,.22)';
        var a = (A0 + SPAN * f) * Math.PI / 180;
        k.style.left = ((100 + R * Math.cos(a)) / 2) + '%';
        k.style.top = ((100 + R * Math.sin(a)) / 2) + '%';

        /* Треугольник текущей температуры: постоянный размер в px на любом экране */
        var cm = $('thCurMark');
        if (status.valid && typeof status.cur === 'number') {
            var cf = Math.max(0, Math.min(1, (status.cur - minT()) / sp));
            var ca = (A0 + SPAN * cf) * Math.PI / 180, deg = (A0 + SPAN * cf) + 90;
            var dpx = $('thDialWrap').clientWidth || 200, ms = MARK_PX * 200 / (MARK_W * dpx);
            var Rm = 99 + 5 * ms;
            cm.setAttribute('transform', 'translate(' + (100 + Rm * Math.cos(ca)).toFixed(2) + ',' +
                (100 + Rm * Math.sin(ca)).toFixed(2) + ') rotate(' + deg.toFixed(1) + ') scale(' + ms.toFixed(3) + ')');
            cm.style.display = '';
        } else {
            cm.style.display = 'none';
        }

        var heat = !off && !!status.relay;
        var ic = $('thStIco');
        ic.className = 'stico' + (off ? ' off' : (heat ? ' heat' : ''));
        ic.title = off ? 'Термостат выключен' : (heat ? 'Идёт нагрев' : 'Уставка достигнута, ожидание');
        $('thWarm').className = 'warm' + (heat ? ' on' : '');

        var roomBox = $('thRoomBox');
        $('thRoom').textContent = (status.valid && typeof status.cur === 'number') ? fmt1(status.cur) : '--';
        roomBox.style.opacity = status.valid ? 1 : .45;
        roomBox.title = status.valid ? 'Температура в комнате' : 'Датчик не отвечает';
        // Влажность — в своей карточке под графиком: в дуге, как у Beok, только температуры
        $('thRhV').textContent = (status.valid && typeof status.rh === 'number') ? Math.round(status.rh) + ' %' : '—';
    }

    /* ================================================================
       Состояние: режимы, предупреждения
       ================================================================ */

    function renderStatus() {
        if (!status) return;
        renderDial();

        var bs = $('thMode').getElementsByTagName('button');
        for (var i = 0; i < bs.length; i++) {
            bs[i].className = 'mbtn' + (bs[i].getAttribute('data-m') === status.mode ? ' on' : '');
        }

        var warn = '';
        if (!status.valid) warn = 'Нет показаний датчика SHT41 — нагрев выключен.';
        else if (!status.clockOk) warn = 'Часы не выставлены — расписание в режиме «Авто» не работает.';
        else if (status.service) warn = 'Сервисный режим (экран GPIO): реле и датчик отключены.';
        var w = $('thWarn');
        w.textContent = warn;
        w.style.display = warn ? '' : 'none';

        nextPoint();
        redrawChartIfNeed();
        renderLive();
    }

    /* ================================================================
       Живые значения для модалки настроек (секция «Термостат»):
       то же состояние прибора, что уходит в HA и приходит из HA
       ================================================================ */

    var MODE_RU = { off: 'Выкл', manual: 'Ручной', auto: 'Авто', eco: 'Эко' };

    function renderLive() {
        if (!$('thLive')) return;
        var s = status;
        $('thLiveCur').textContent = (s && s.valid && typeof s.cur === 'number') ? fmt1(s.cur) + ' °C' : '—';
        $('thLiveTgt').textContent = s ? fmt1(s.target) + ' °C' : '—';
        $('thLiveMode').textContent = s ? (MODE_RU[s.mode] || s.mode) : '—';
        var h = $('thLiveHeat'), on = s && s.mode !== 'off' && s.relay;
        h.textContent = !s ? '—' : (s.mode === 'off' ? 'Выключен' : (s.relay ? 'Идёт нагрев' : 'Ожидание'));
        h.className = on ? 'heat' : '';

        // «След. точку» уже посчитал nextPoint() для главного экрана — берём оттуда
        var nv = $('thNextV') ? $('thNextV').textContent : '';
        var nd = $('thNextD') ? $('thNextD').textContent : '';
        $('thLiveNext').textContent = (!nv || nv === '—') ? (nd || '—') : (nv + ' · ' + nd);
    }

    /* ================================================================
       Диск: команды (порт Beok adj()/drag, app.js:198–223)
       ================================================================ */

    function flushTarget() {
        clearTimeout(adjTimer);
        if (pendingTarget === null || !status) return;
        var t = pendingTarget;
        postJson(API.th, { target: t }).then(function (d) {
            if (d.status) status = d.status;
            pendingTarget = null;
            renderStatus();
        }).catch(function () {
            pendingTarget = null;
            renderStatus();
            NW.toast('Не удалось изменить уставку');
        });
    }
    function scheduleTarget(delay) {
        clearTimeout(adjTimer);
        holdUntil = Date.now() + delay + 2000;
        adjTimer = setTimeout(flushTarget, delay);
    }

    /* ± шаг 0,5 °C; серию нажатий копим и отправляем одним запросом через 0,4 с */
    function adj(d) {
        if (!status || status.mode === 'off') return;
        var t = shown();
        t = d > 0 ? Math.floor(t * 2) / 2 + 0.5 : Math.ceil(t * 2) / 2 - 0.5;
        pendingTarget = clamp(t, minT(), maxT());
        renderDial();
        scheduleTarget(400);
    }

    function fromPoint(cx, cy) {
        var r = $('thDialWrap').getBoundingClientRect();
        var a = (Math.atan2(cy - (r.top + r.height / 2), cx - (r.left + r.width / 2)) * 180 / Math.PI + 360) % 360;
        var d = (a - A0 + 360) % 360;
        if (d > SPAN) return null;
        var t = Math.round((minT() + (d / SPAN) * (maxT() - minT())) / SNAP) * SNAP;
        return clamp(t, minT(), maxT());
    }

    function bindDial() {
        var wrap = $('thDialWrap');
        wrap.addEventListener('pointerdown', function (ev) {
            if (!status || status.mode === 'off') return;
            if (closestCls(ev.target, 'dadj')) return;
            var v = fromPoint(ev.clientX, ev.clientY);
            if (v === null && !closestCls(ev.target, 'knb')) return;
            dragging = true;
            if (v !== null) { pendingTarget = v; renderDial(); }
            try { wrap.setPointerCapture(ev.pointerId); } catch (e) { /* старый браузер */ }
            ev.preventDefault();
        });
        wrap.addEventListener('pointermove', function (ev) {
            if (!dragging) return;
            var v = fromPoint(ev.clientX, ev.clientY);
            if (v !== null) { pendingTarget = v; renderDial(); }
        });
        function end() {
            if (!dragging) return;
            dragging = false;
            flushTarget();
        }
        wrap.addEventListener('pointerup', end);
        wrap.addEventListener('pointercancel', end);
        $('thMinus').addEventListener('click', function () { adj(-1); });
        $('thPlus').addEventListener('click', function () { adj(1); });
        window.addEventListener('resize', function () { renderDial(); });
    }

    /* Команда термостату; ответ — новое состояние, сразу его и показываем (Beok send()) */
    function sendCmd(body) {
        return postJson(API.th, body).then(function (d) {
            if (d.status) {
                status = d.status;
                pendingTarget = null; holdUntil = 0;
                renderStatus();
            }
        }).catch(fail);
    }

    /* Кнопки режимов — как в Beok (setMode / ecoBtn / offBtn):
       «Эко» — переключатель, как кнопка на корпусе: из эко прошивка возвращает
       в режим, из которого в него пришли; «Выкл» — только с подтверждением. */
    function bindMode() {
        $('thMode').addEventListener('click', function (ev) {
            var b = ev.target;
            while (b && b !== this && b.tagName !== 'BUTTON') b = b.parentNode;
            if (!b || b === this || !status) return;
            var m = b.getAttribute('data-m');
            if (m === 'eco') { sendCmd({ eco: 'toggle' }); return; }
            if (m === 'off') {
                if (status.mode === 'off') return;
                NW.ask('Выключить панель?', 'Экран погаснет, обогрев отключится. Включить панель можно из веб-интерфейса или Home Assistant. После подачи питания панель включится сама.',
                       'Выключить', function () { sendCmd({ mode: 'off' }); }, true);
                return;
            }
            if (m) sendCmd({ mode: m });
        });
    }

    /* ================================================================
       График за сутки (порт Beok drawChart(), app.js:245–431)
       История панели привязана к полуночи; складываем в скользящие сутки:
       правый край — текущий слот, левый — сутки назад.
       ================================================================ */

    function roll(arr, cur) {
        if (!arr || cur < 0 || cur >= arr.length) return arr || [];
        return arr.slice(cur + 1).concat(arr.slice(0, cur + 1));
    }

    function heatRanges(heat) {
        var out = [], start = -1;
        for (var i = 0; i < heat.length; i++) {
            if (heat[i]) { if (start < 0) start = i; }
            else if (start >= 0) { out.push([start, i - 1]); start = -1; }
        }
        if (start >= 0) out.push([start, heat.length - 1]);
        return out;
    }

    function loadHist() {
        lastHist = Date.now();
        getJson(API.hist).then(function (d) {
            var cur = d.current;
            var t = roll(d.temp, cur), h = roll(d.heat, cur);
            ch = { t: t, heatR: heatRanges(h), n: (d.temp || []).length, step: d.step || 300 };
            chartSig = '';   // перерисовать при следующем состоянии
            drawChart();
            drawMinis();
        }).catch(function () { /* повторим по опросу */ });
    }

    function xLabels(W, L, Rp) {
        var ax = $('thAx');
        if (!ax) return;
        if (!status || !status.clockOk) {
            if (ax.className !== 'axl') {
                ax.className = 'axl';
                ax.innerHTML = '<span>−24 ч</span><span>−18 ч</span><span>−12 ч</span><span>−6 ч</span><span>сейчас</span>';
            }
            return;
        }
        var hm = nowHM(), now = hm[0] + hm[1] / 60, h, fr, x, out = '', gw = W - L - Rp;
        var cw = (parseFloat(getComputedStyle(ax).fontSize) || 13) * .62;  /* ширина знака моноширинного шрифта */
        for (h = 0; h < 24; h += 6) {
            fr = 1 - ((now - h + 24) % 24) / 24;
            x = L + fr * gw;
            var half = String(h).length * cw / 2 + 1.5 * cw;
            if (x - half < 0 || x + half > W - Rp - 6 * cw - cw) continue;  /* не налезать на край и на «сейчас» */
            out += '<span class="x" style="left:' + x.toFixed(1) + 'px">' + h + ':00</span>';
        }
        ax.className = 'axl abs';
        ax.innerHTML = '<span class="ph">0</span>' + out + '<span class="x now">сейчас</span>';
    }

    /* Время слота: справа «сейчас», шаг — ch.step секунд */
    function slotTime(k) {
        var step = ch ? ch.step : 300, n = ch ? ch.n : 288;
        var ago = (n - 1 - k) * step / 60;
        if (status && status.clockOk) {
            var hm = nowHM(), m = ((hm[0] * 60 + hm[1] - Math.round(ago)) % 1440 + 1440) % 1440;
            return pad2(Math.floor(m / 60)) + ':' + pad2(m % 60);
        }
        return '−' + (ago / 60).toFixed(1).replace('.', ',') + ' ч';
    }

    function drawChart() {
        var canvas = $('thCh');
        if (!canvas || !ch) return;
        var ctx = canvas.getContext('2d');
        var rect = canvas.parentNode.getBoundingClientRect();
        if (rect.width < 2 || rect.height < 2) return;
        var dp = window.devicePixelRatio || 1;
        canvas.width = Math.round(rect.width * dp);
        canvas.height = Math.round(rect.height * dp);
        ctx.setTransform(dp, 0, 0, dp, 0, 0);
        ctx.clearRect(0, 0, rect.width, rect.height);

        var W = rect.width, Ht = rect.height;
        var L = parseFloat(cssVar('--chart-pad-l')) || 48;
        var Rp = parseFloat(cssVar('--chart-pad-r')) || 12;
        var T = 12, B = 8, gw = W - L - Rp, gh = Ht - T - B;
        xLabels(W, L, Rp);
        if (gw < 10 || gh < 10) return;

        var t = ch.t, n = ch.n, vals = [], i;
        for (i = 0; i < t.length; i++) if (t[i] !== null && t[i] !== undefined) vals.push(t[i]);
        var off = status && status.mode === 'off';
        var setp = (status && !off && typeof status.target === 'number') ? status.target : null;
        var all = vals.slice();
        if (setp !== null) all.push(setp);

        /* Ось Y: четыре линии с круглым шагом */
        var mn = all.length ? Math.min.apply(null, all) : 18, mx = all.length ? Math.max.apply(null, all) : 24;
        var mg = Math.max(.3, (mx - mn) * .15), steps = [.5, 1, 1.5, 2, 2.5, 3, 4, 5, 10], st = 10, lo;
        for (i = 0; i < steps.length; i++) { st = steps[i]; lo = Math.floor((mn - mg) / st) * st; if (lo + 3 * st >= mx + mg - 1e-6) break; }
        var hi = lo + 3 * st;
        function Y(v) { return T + gh - (v - lo) / (hi - lo) * gh; }
        function X(k) { return L + (n > 1 ? k / (n - 1) : 0) * gw; }

        var cGrid = cssVar('--chart-grid'), cLbl = cssVar('--chart-lbl'),
            cLine = cssVar('--chart-line'), cF1 = cssVar('--chart-fill-1'),
            cF2 = cssVar('--chart-fill-2'), cSet = cssVar('--chart-set');
        ctx.font = '12px ' + (window.getComputedStyle(canvas).fontFamily || 'monospace');
        ctx.textBaseline = 'middle';
        ctx.lineWidth = 1;

        for (var k2 = 0; k2 <= 3; k2++) {
            var v2 = lo + st * k2;
            ctx.setLineDash([2, 6]);
            ctx.strokeStyle = cGrid;
            ctx.beginPath();
            ctx.moveTo(L, Y(v2));
            ctx.lineTo(W - Rp, Y(v2));
            ctx.stroke();
            ctx.setLineDash([]);
            ctx.fillStyle = cLbl;
            ctx.textAlign = 'right';
            ctx.fillText((v2 % 1 ? v2.toFixed(1).replace('.', ',') : v2.toFixed(0)), L - 9, Y(v2));
        }

        if (!vals.length) {
            ctx.textAlign = 'center';
            ctx.fillStyle = cLbl;
            ctx.font = '13px ' + (window.getComputedStyle(canvas).fontFamily || 'sans-serif');
            ctx.fillText(status && !status.clockOk ? 'Нет данных — часы не синхронизированы' : 'Нет данных', L + gw / 2, T + gh / 2);
        } else {
            /* Разрыв в данных начинает новый кусок линии и заливки */
            var segs = [], curSeg = null;
            for (i = 0; i < t.length; i++) {
                if (t[i] === null || t[i] === undefined) { curSeg = null; continue; }
                if (!curSeg) { curSeg = []; segs.push(curSeg); }
                curSeg.push([X(i), Y(t[i])]);
            }
            var gr = ctx.createLinearGradient(0, T, 0, T + gh);
            gr.addColorStop(0, cF1);
            gr.addColorStop(1, cF2);
            segs.forEach(function (s) {
                if (s.length < 2) return;
                ctx.beginPath();
                ctx.moveTo(s[0][0], T + gh);
                s.forEach(function (p) { ctx.lineTo(p[0], p[1]); });
                ctx.lineTo(s[s.length - 1][0], T + gh);
                ctx.closePath();
                ctx.fillStyle = gr;
                ctx.fill();
            });
            ctx.strokeStyle = cLine;
            ctx.lineWidth = 2.4;
            ctx.lineJoin = 'round';
            segs.forEach(function (s) {
                ctx.beginPath();
                s.forEach(function (p, j) { j ? ctx.lineTo(p[0], p[1]) : ctx.moveTo(p[0], p[1]); });
                if (s.length === 1) ctx.lineTo(s[0][0] + 1, s[0][1]);
                ctx.stroke();
            });
        }

        /* Периоды обогрева — оранжевая полоса у нижнего края */
        ctx.fillStyle = cssVar('--chart-heat') || 'rgba(224,138,0,.55)';
        ch.heatR.forEach(function (rg) {
            var x1 = X(rg[0]), x2 = Math.min(W - Rp, X(rg[1] + 1));
            ctx.fillRect(x1, T + gh - 5, Math.max(2, x2 - x1), 5);
        });

        /* Линия уставки */
        if (setp !== null) {
            ctx.beginPath();
            ctx.moveTo(L, Y(setp));
            ctx.lineTo(W - Rp, Y(setp));
            ctx.strokeStyle = cSet;
            ctx.lineWidth = 1;
            ctx.setLineDash([5, 5]);
            ctx.stroke();
            ctx.setLineDash([]);
        }

        /* Наведение: вертикаль, точка на кривой и подсказка */
        var tip = $('thTip');
        CH_GEO = { L: L, gw: gw, n: n };
        if (chHover < 0 || chHover >= t.length || t[chHover] === null || t[chHover] === undefined) {
            tip.style.display = 'none';
            return;
        }
        var hx = X(chHover), hy = Y(t[chHover]);
        ctx.beginPath();
        ctx.moveTo(hx, T);
        ctx.lineTo(hx, T + gh);
        ctx.strokeStyle = cLbl;
        ctx.lineWidth = 1;
        ctx.setLineDash([3, 4]);
        ctx.stroke();
        ctx.setLineDash([]);
        ctx.beginPath();
        ctx.arc(hx, hy, 4.5, 0, Math.PI * 2);
        ctx.fillStyle = cssVar('--panel');
        ctx.fill();
        ctx.lineWidth = 2.4;
        ctx.strokeStyle = cLine;
        ctx.stroke();
        var on = ch.heatR.some(function (rg) { return chHover >= rg[0] && chHover <= rg[1]; });
        tip.innerHTML = slotTime(chHover) + ' · <b>' + fmt1(t[chHover]) + '°</b>' +
            (on ? ' · <span class="hot">обогрев</span>' : '');
        tip.style.display = 'block';
        /* У краёв подсказку не выпускаем за панель */
        var tw = tip.offsetWidth || 100, lx = Math.max(tw / 2 + 2, Math.min(W - tw / 2 - 2, hx));
        tip.style.left = lx + 'px';
        tip.style.top = hy + 'px';
    }

    function redrawChartIfNeed() {
        if (!ch) return;
        var sig = status ? status.target + '|' + status.mode + '|' + status.valid : '';
        var m = nowHM()[1];
        if (sig !== chartSig || m !== chartMin) {
            chartSig = sig;
            chartMin = m;
            drawChart();
        }
    }

    function bindChart() {
        var cw = document.querySelector('#thChartPanel .chart-wrap');
        if (cw) {
            function move(ev) {
                if (!ch || !ch.t.length) return;
                var r = cw.getBoundingClientRect(), x = ev.clientX - r.left;
                var k = Math.round((x - CH_GEO.L) / CH_GEO.gw * (CH_GEO.n - 1));
                k = Math.max(0, Math.min(CH_GEO.n - 1, k));
                if (k !== chHover) { chHover = k; drawChart(); }
            }
            function leave() { if (chHover >= 0) { chHover = -1; drawChart(); } }
            cw.addEventListener('pointermove', move);
            cw.addEventListener('pointerdown', move);
            cw.addEventListener('pointerleave', leave);
            cw.addEventListener('pointercancel', leave);
        }

        /* Разворот графика на весь экран: двойной тап по шапке, только в альбомной */
        var panel = $('thChartPanel');
        var head = panel && panel.querySelector('.sec-title');
        function isLandscape() { return window.matchMedia('(orientation: landscape)').matches; }
        function collapse() {
            if (panel && panel.classList.contains('expanded')) {
                panel.classList.remove('expanded');
                setTimeout(drawChart, 60);
            }
        }
        if (head) {
            head.addEventListener('dblclick', function () {
                if (!isLandscape()) return;
                panel.classList.toggle('expanded');
                setTimeout(drawChart, 60);
            });
        }
        document.addEventListener('keydown', function (e) { if (e.key === 'Escape') collapse(); });
        var mqPort = window.matchMedia('(orientation: portrait)');
        if (mqPort.addEventListener) mqPort.addEventListener('change', collapse);
        else window.addEventListener('orientationchange', function () { setTimeout(collapse, 250); });
        if (window.ResizeObserver && panel) {
            new ResizeObserver(function () {
                clearTimeout(window._thRz);
                window._thRz = setTimeout(drawChart, 80);
            }).observe(panel.querySelector('.chart-wrap'));
        } else {
            window.addEventListener('resize', function () {
                clearTimeout(window._thRz);
                window._thRz = setTimeout(drawChart, 150);
            });
        }
        window.addEventListener('orientationchange', function () { setTimeout(drawChart, 300); });
    }

    /* ================================================================
       Мини-карточки (порт Beok drawMinis()/nextPoint(), app.js:226–244, 391–407)
       ================================================================ */

    function drawMinis() {
        if (!ch) return;
        var t = ch.t, step = ch.step, vals = [], i;
        for (i = 0; i < t.length; i++) if (t[i] !== null && t[i] !== undefined) vals.push(t[i]);
        if (!vals.length) {
            $('thHeatV').textContent = '—';
            $('thHeatD').textContent = '';
            $('thMmV').textContent = '—';
            $('thAvgV').textContent = '—';
            return;
        }
        var slots = 0;
        ch.heatR.forEach(function (rg) { slots += rg[1] - rg[0] + 1; });
        var min = Math.round(slots * step / 60), hh = Math.floor(min / 60), mm = min % 60;
        $('thHeatV').textContent = hh + ' ч ' + mm + ' м';
        $('thHeatD').textContent = plural(ch.heatR.length, ['цикл', 'цикла', 'циклов']) +
            ' · ' + Math.round(min / 1440 * 100) + ' % суток';
        var mn = Math.min.apply(null, vals), mx = Math.max.apply(null, vals), sum = 0;
        for (i = 0; i < vals.length; i++) sum += vals[i];
        $('thMmV').textContent = fmt1(mn) + '° / ' + fmt1(mx) + '°';
        $('thAvgV').textContent = fmt1(sum / vals.length) + '°';
    }

    /* «След. точка» — только в режиме «Авто»: в «Эко» и «Ручном» расписание не действует */
    function nextPoint() {
        var v = $('thNextV'), d = $('thNextD');
        if (!status || status.mode !== 'auto') {
            v.textContent = '—';
            d.textContent = !status ? '' :
                (status.mode === 'eco' ? 'режим эко: ' + fmt1(set ? set.eco : 0) + '°' :
                 status.mode === 'off' ? 'термостат выключен' : 'расписание не активно');
            return;
        }
        if (!status.clockOk) { v.textContent = '—'; d.textContent = 'часы не синхронизированы'; return; }
        if (!set) { v.textContent = '—'; d.textContent = ''; return; }
        var list = status.weekend ? set.weekend : set.weekday;
        if (!list || !list.length) { v.textContent = '—'; d.textContent = ''; return; }
        var hm = nowHM(), now = hm[0] * 60 + hm[1], best = null, i, m;
        for (i = 0; i < list.length; i++) {
            m = list[i].h * 60 + list[i].m;
            if (m > now && (!best || m < best.m)) best = { m: m, p: list[i] };
        }
        if (!best) {
            for (i = 0; i < list.length; i++) {
                m = list[i].h * 60 + list[i].m;
                if (!best || m < best.m) best = { m: m, p: list[i] };
            }
        }
        if (!best) { v.textContent = '—'; d.textContent = ''; return; }
        v.textContent = pad2(best.p.h) + ':' + pad2(best.p.m);
        var tp = best.p.t;
        d.textContent = (tp < status.target ? 'снизится до ' : (tp > status.target ? 'повысится до ' : 'останется ')) +
            fmt1(tp) + '°';
    }

    /* ================================================================
       Настройки: разделы «Расписание» и «Термостат» модалки nw-core.
       Порт Beok webui/thermostat/app.js (fillSec/saveSec/drawList/…):
       та же разметка, то же поведение, отличается только транспорт —
       GET/POST /api/thermostat вместо /th/state, /th/set, /th/sched.

       Температуры внутри раздела расписания — в десятых °C, как в Beok:
       точка = [час, минута, t10]. Наружу (API панели) — {h, m, t} в °C.
       ================================================================ */

    /* Раздел с несохранёнными правками не перезаполняем — иначе загрузка
       затёрла бы ввод (Beok fillAll). Флаг «не сохранено» ведёт nw-core:
       он красит кнопку раздела в меню классом dirty-s. */
    function isDirty(k) {
        var b = document.querySelector('#snav button[data-s="' + k + '"]');
        return !!(b && b.classList.contains('dirty-s'));
    }

    /* Пометить раздел «не сохранено» из кода (кнопки −/+, удаление точки):
       nw-core ловит input на модалке и сам ищет раздел через closest('.sp'). */
    function markSec(k) {
        var pane = $('sp_' + k), ev;
        if (!pane) return;
        try { ev = new Event('input', { bubbles: true }); }
        catch (e) { ev = document.createEvent('Event'); ev.initEvent('input', true, true); }
        pane.dispatchEvent(ev);
    }
    function markSched() { markSec('sched'); }

    /* Пределы уставки из настроек термостата, в десятых °C (S.min/S.max у Beok) */
    function min10() { return set ? Math.round(set.min * 10) : 50; }
    function max10() { return set ? Math.round(set.max * 10) : 350; }
    function t10(id) { return Math.round(parseFloat($(id).value) * 10); }
    function f1(v) { return (Math.round(v * 10) / 10).toFixed(1); }

    function loadSettings(quiet) {
        return getJson(API.th).then(function (d) {
            set = d.settings;
            if (d.status) status = d.status;
            fillAll();
            renderStatus();
            return set;
        }).catch(function (e) { if (!quiet) fail(e); throw e; });
    }

    function fillAll() { ['sched', 'therm'].forEach(function (k) { if (!isDirty(k)) fillSec(k); }); }
    function fillSec(k) {
        if (!set) return;
        if (k === 'sched') { schedFromState(); drawPts(); }
        if (k === 'therm') {
            $('hyst').value = f1(set.hyst); $('corr').value = f1(set.offset || 0); $('eco').value = f1(set.eco);
            $('relayInt').value = set.relayMinSec; $('tmin').value = f1(set.min); $('tmax').value = f1(set.max);
        }
    }

    /* ---------- Расписание ----------
       Прошивка хранит фиксированное число точек (будни 6, выходные 2).
       Меньше точек — прошивка добивает повтором последней: две одинаковые
       точки подряд ничего не меняют. При чтении такие повторы схлопываем. */
    var SCH = { week: 0, wd: [], we: [] };
    function schedDedupe(list) {
        var out = [], seen = {};
        (list || []).forEach(function (p) {
            var key = p[0] + ':' + p[1] + ':' + p[2];
            if (!seen[key]) { seen[key] = 1; out.push([p[0], p[1], p[2]]); }
        });
        return out.sort(function (a, b) { return a[0] * 60 + a[1] - b[0] * 60 - b[1]; });
    }
    /* Список API {h, m, t °C} -> точки [h, m, t10] */
    function fromApi(list) {
        return (list || []).map(function (p) { return [p.h, p.m, Math.round(p.t * 10)]; });
    }
    /* Сколько точек вмещает таблица прошивки: столько, сколько она отдала */
    function schedMax(k) {
        var l = set ? (k === 'wd' ? set.weekday : set.weekend) : null;
        return (l && l.length) || 1;
    }
    function schedFromState() {
        SCH = { week: set.week, wd: schedDedupe(fromApi(set.weekday)), we: schedDedupe(fromApi(set.weekend)) };
        $('week').value = String(set.week);
    }
    function drawPts() { ['wd', 'we'].forEach(drawList); }
    function drawList(k) {
        var box = $('pts_' + k), list = SCH[k], h = '', lo = min10(), hi = max10();
        $('ttl_we').textContent = SCH.week == 1 ? 'Воскресенье' : 'Выходные';
        $('ttl_wd').textContent = SCH.week == 2 ? 'Все дни' : 'Будни';
        if (k === 'we' && SCH.week == 2) {
            box.innerHTML = '<div class="hint">Не используется: все 7 дней по расписанию будней.</div>';
            $('bar_we').innerHTML = '';
            box.parentNode.classList.add('off');
            return;
        }
        box.parentNode.classList.remove('off');
        list.forEach(function (p, i) {
            h += '<div class="pt"><span class="n">' + (i + 1) + '</span>' +
                 '<input type="time" data-i="' + i + '" data-f="t" value="' + pad2(p[0]) + ':' + pad2(p[1]) + '" aria-label="Время точки ' + (i + 1) + '">' +
                 /* Температура: «−» [поле] «+», шаг 0,5 °C. Поле осталось — можно и ввести число */
                 '<span class="tstep">' +
                 '<button class="sb" type="button" data-i="' + i + '" data-step="-5" aria-label="Холоднее на 0,5 °C, точка ' + (i + 1) + '"' + (p[2] <= lo ? ' disabled' : '') + '>−</button>' +
                 '<input type="number" step="0.5" inputmode="decimal" data-i="' + i + '" data-f="v" value="' + (p[2] / 10).toFixed(1) + '" aria-label="Температура точки ' + (i + 1) + '">' +
                 '<button class="sb" type="button" data-i="' + i + '" data-step="5" aria-label="Теплее на 0,5 °C, точка ' + (i + 1) + '"' + (p[2] >= hi ? ' disabled' : '') + '>+</button>' +
                 '</span>' +
                 '<span class="unit">°C</span><span class="till" data-till="' + i + '"></span>' +
                 (list.length > 1 ? '<button class="x" type="button" data-del="' + i + '" title="Удалить точку">✕</button>' : '') + '</div>';
        });
        if (list.length < schedMax(k)) h += '<button class="ptadd" type="button" data-add>+ точка</button>';
        box.innerHTML = h;
        drawBar(k);
    }
    /* «до hh:mm» — до следующей по времени точки (последняя — до первой на следующие сутки) */
    function drawTill(k) {
        var list = SCH[k], m = list.map(function (p) { return p[0] * 60 + p[1]; });
        NW.qa('#pts_' + k + ' [data-till]').forEach(function (el) {
            var i = +el.getAttribute('data-till'), cur = m[i], nx = null;
            m.forEach(function (v) { if (v > cur && (nx === null || v < nx)) nx = v; });
            var next = nx === null;
            if (next) nx = Math.min.apply(null, m);
            el.textContent = list.length < 2 ? 'весь день' : 'до ' + pad2(Math.floor(nx / 60)) + ':' + pad2(nx % 60) + (next ? ' след. дня' : '');
        });
    }
    /* Полоса суток под списком: цвет — от синего (15°) к оранжевому (24°), как в Beok */
    function drawBar(k) {
        drawTill(k);
        var bar = $('bar_' + k), list = SCH[k];
        if (!list.length) { bar.innerHTML = ''; return; }
        var s = list.map(function (p) { return { m: p[0] * 60 + p[1], t: p[2] / 10 }; })
                    .sort(function (a, b) { return a.m - b.m; });
        var pts = [{ m: 0, t: s[s.length - 1].t }].concat(s).concat([{ m: 1440, t: 0 }]), h = '';
        for (var i = 0; i < pts.length - 1; i++) {
            var w = (pts[i + 1].m - pts[i].m) / 1440 * 100, v = pts[i].t;
            if (w <= 0) continue;
            var f = Math.max(0, Math.min(1, (v - 15) / (24 - 15))), hv = 214 + (26 - 214) * f;
            h += '<i style="width:' + w + '%;background:hsl(' + hv.toFixed(0) + ',55%,29%)"><span>' +
                 (w > 9 ? v.toFixed(1).replace('.', ',') + '°' : '') + '</span></i>';
        }
        bar.innerHTML = h;
    }
    /* Температура точки i (десятые °C): шаг 0,5, границы min…max из настроек термостата.
       Правим поле и кнопки на месте, без перерисовки списка — фокус и прокрутка не сбиваются. */
    function setPtT(k, i, t) {
        var p = SCH[k][i];
        if (!p) return;
        t = Math.round(t / 5) * 5;
        t = Math.max(min10(), Math.min(max10(), t));
        p[2] = t;
        var row = $('pts_' + k).querySelector('[data-f="v"][data-i="' + i + '"]');
        if (row) {
            row.value = (t / 10).toFixed(1);
            var b = row.parentNode.querySelectorAll('[data-step]');
            if (b.length === 2) { b[0].disabled = t <= min10(); b[1].disabled = t >= max10(); }
        }
        drawBar(k);
    }
    /* Автоповтор «−»/«+»: удержание дольше 450 мс шагает само — сначала раз в 150 мс,
       после 8 шагов раз в 70 мс (15 → 22 °C ~ за 1,5 с). Короткое нажатие — обычный click,
       один шаг. Начали прокручивать пальцем — браузер шлёт pointercancel, повтора нет.
       На границе min/max кнопка выключается, и повтор останавливается сам. */
    var rep = { t: 0, b: null, k: '', n: 0, did: false };
    function repStop() { clearTimeout(rep.t); rep.t = 0; rep.b = null; }
    function repTick() {
        var b = rep.b, k = rep.k, i = b ? +b.getAttribute('data-i') : -1;
        if (!b || b.disabled || !b.isConnected || !SCH[k][i]) { repStop(); return; }
        setPtT(k, i, SCH[k][i][2] + (+b.getAttribute('data-step')));
        markSched();
        rep.did = true; rep.n++;
        rep.t = setTimeout(repTick, rep.n < 8 ? 150 : 70);
    }

    function bindSched() {
        ['wd', 'we'].forEach(function (k) {
            var box = $('pts_' + k);
            box.addEventListener('input', function (e) {
                var t = e.target, p = SCH[k][+t.getAttribute('data-i')];
                if (!p) return;
                if (t.getAttribute('data-f') === 't') { var a = t.value.split(':'); p[0] = +a[0] || 0; p[1] = +a[1] || 0; }
                else { var v = Math.round(parseFloat(t.value) * 2) / 2; if (!isNaN(v)) p[2] = Math.round(v * 10); }  /* шаг 0,5 °C, как у уставки */
                drawBar(k);
            });
            /* Набранное руками число при уходе с поля приводим к шагу 0,5 и границам min…max */
            box.addEventListener('change', function (e) {
                var t = e.target, p = SCH[k][+t.getAttribute('data-i')];
                if (!p || t.getAttribute('data-f') !== 'v') return;
                setPtT(k, +t.getAttribute('data-i'), p[2]);
            });
            /* Удержание «−»/«+» — автоповтор (см. repTick) */
            box.addEventListener('pointerdown', function (e) {
                var b = e.target.closest('[data-step]');
                if (!b || b.disabled || e.button > 0) return;
                repStop(); rep.b = b; rep.k = k; rep.n = 0; rep.did = false;
                rep.t = setTimeout(repTick, 450);
            });
            /* Мышь ушла с кнопки, не отпустив, — повтор прекращаем */
            box.addEventListener('pointerout', function (e) {
                if (rep.b && e.target === rep.b && !rep.b.contains(e.relatedTarget)) repStop();
            });
            /* Долгое нажатие пальцем не должно открывать меню или выделять текст */
            box.addEventListener('contextmenu', function (e) { if (e.target.closest('[data-step]')) e.preventDefault(); });
            box.addEventListener('click', function (e) {
                var sb = e.target.closest('[data-step]');
                if (sb) {
                    if (rep.did) { rep.did = false; return; }   /* шаги уже сделал автоповтор */
                    var i = +sb.getAttribute('data-i'), p = SCH[k][i];
                    if (!p) return;
                    setPtT(k, i, p[2] + (+sb.getAttribute('data-step')));
                    markSched();
                    return;
                }
                var d = e.target.closest('[data-del]');
                if (d) { SCH[k].splice(+d.getAttribute('data-del'), 1); markSched(); drawList(k); return; }
                if (e.target.hasAttribute('data-add')) {
                    /* Новая точка — через час после последней, с её температурой */
                    var last = SCH[k][SCH[k].length - 1],
                        np = last ? [Math.min(23, last[0] + 1), last[1], last[2]] : [12, 0, 200];
                    SCH[k].push(np); markSched(); drawList(k);
                }
            });
        });
        ['pointerup', 'pointercancel'].forEach(function (ev) {
            document.addEventListener(ev, function () {
                if (!rep.b) return;
                repStop();
                /* click после отпускания пропускаем (шаги уже сделаны); если его не будет — флаг гаснет сам */
                if (rep.did) setTimeout(function () { rep.did = false; }, 400);
            });
        });
        window.addEventListener('blur', repStop);
        $('week').addEventListener('change', function () { SCH.week = +this.value; drawPts(); });
    }

    /* Точки [h, m, t10] -> список API {h, m, t °C} */
    function toApi(list) {
        return list.map(function (p) { return { h: p[0], m: p[1], t: p[2] / 10 }; });
    }

    /* Всё расписание одним запросом: тип недели и оба списка. Прошивка применяет
       его целиком под одной блокировкой; список короче таблицы она сама добивает
       последней точкой. При «все 7 дней» выходные не трогаем (как Beok). */
    function saveSched() {
        var body = { week: SCH.week }, bad = '';
        [['wd', 'weekday'], ['we', 'weekend']].forEach(function (pr) {
            var k = pr[0], list = schedDedupe(SCH[k]);
            if (k === 'we' && SCH.week == 2) return;
            if (!list.length) { bad = bad || 'пустой список'; return; }
            body[pr[1]] = toApi(list);
        });
        if (bad) { NW.toast('Нужна хотя бы одна точка'); return Promise.resolve(false); }
        return postJson(API.th, { settings: body }).then(function () {
            return loadSettings(true);
        }).then(function () {
            fillSec('sched');                 /* раздел уже не «грязный» — перерисуем из прибора */
            if (ch) { drawChart(); drawMinis(); }
            NW.toast('Расписание сохранено');
            return true;
        });
    }

    /* Параметры регулятора. Проверка — как у Beok: только «не выше» > «не ниже»;
       остальные пределы держит прошивка (гистерезис 0,1…5, калибровка ±5, пауза 0…3600). */
    function saveTherm() {
        var mn = t10('tmin'), mx = t10('tmax');
        if (!(mx > mn)) { NW.toast('«Не выше» должно быть больше «не ниже»'); return Promise.resolve(false); }
        var body = { min: mn / 10, max: mx / 10 },
            num = { hyst: 'hyst', offset: 'corr', eco: 'eco' };
        Object.keys(num).forEach(function (key) {
            var v = t10(num[key]);
            if (!isNaN(v)) body[key] = v / 10;
        });
        var ri = parseInt($('relayInt').value, 10);
        body.relayMinSec = isNaN(ri) ? 0 : ri;
        return postJson(API.th, { settings: body }).then(function () {
            return loadSettings(true);
        }).then(function () {
            fillSec('therm');
            /* Пределы min…max влияют на кнопки «−»/«+» расписания */
            if (!isDirty('sched')) fillSec('sched');
            if (ch) { drawChart(); drawMinis(); }
            NW.toast('Сохранено');
            return true;
        });
    }

    function bindSettings() { bindSched(); }

    /* ================================================================
       Связь с nw-core: секции и сохранение модалки
       ================================================================ */

    function bindNw() {
        NW.onSection(function (key) {
            if (key !== 'sched' && key !== 'therm') return;
            if (!set) loadSettings(false).catch(function () { /* показали toast */ });
            else if (!isDirty(key)) fillSec(key);
        });
        /* Свои разделы сохраняем сами и возвращаем true — тогда nw-core не шлёт
           общий POST /api/settings/save и сразу снимает «не сохранено». Если
           сохранить не вышло (проверка или сеть) — метку возвращаем. */
        NW.onSave(function (key) {
            if (key !== 'sched' && key !== 'therm') return;
            var btn = $('sp_' + key).querySelector('[data-save]');
            if (btn) btn.disabled = true;
            (key === 'sched' ? saveSched() : saveTherm()).then(function (ok) {
                if (btn) btn.disabled = false;
                if (!ok) markSec(key);
            }).catch(function (e) {
                if (btn) btn.disabled = false;
                markSec(key);
                fail(e);
            });
            return true;
        });
    }

    /* ================================================================
       Вкладки главного экрана: Термостат / Экраны (в .kicker и в шапке
       альбомной ориентации — два переключателя, синхронизируются в showMain)
       ================================================================ */

    function showMain(name) {
        try { localStorage.setItem('main-tab', name); } catch (e) { /* приватный режим */ }
        $('mt_thermo').style.display = name === 'thermo' ? '' : 'none';
        $('mt_home').style.display = name === 'home' ? 'flex' : 'none';
        ['#mainTabs', '#mainTabsLand'].forEach(function (sel) {
            var box = document.querySelector(sel);
            if (!box) return;
            var bs = box.getElementsByTagName('button');
            for (var i = 0; i < bs.length; i++) bs[i].className = bs[i].getAttribute('data-mt') === name ? 'on' : '';
        });
        if (name === 'thermo') setTimeout(drawChart, 30);   // секция могла быть скрыта
    }

    document.addEventListener('DOMContentLoaded', function () {
        bindDial();
        bindMode();
        bindChart();
        bindSettings();
        bindNw();

        ['#mainTabs', '#mainTabsLand'].forEach(function (sel) {
            var box = document.querySelector(sel);
            if (!box) return;
            box.addEventListener('click', function (ev) {
                var t = ev.target.getAttribute('data-mt');
                if (t) showMain(t);
            });
        });
        var mt = 'thermo';
        try { mt = localStorage.getItem('main-tab') || mt; } catch (e) { /* ignore */ }
        showMain(mt === 'home' ? 'home' : 'thermo');

        loadSettings(true).catch(function () { /* повторим при открытии раздела */ });
        loadHist();

        NW.onState(function (data) {
            if (!data || !data.thermostat) return;
            /* Пока человек крутит дугу, ответ прибора не должен её «отдёргивать» */
            if (!dragging && Date.now() > holdUntil) pendingTarget = null;
            status = data.thermostat;
            renderStatus();
            if (Date.now() - lastHist > 60000) loadHist();
        });
    });
})();
