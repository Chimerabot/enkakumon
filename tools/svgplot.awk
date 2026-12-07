# tools/svgplot.awk - static SVG line chart (mode=line, series="name:col,...") or CDF (mode=cdf, rows "label,value"); at most two series.
function nice(span,   e, f) {
    if (span <= 0) return 1
    e = 10 ^ int(log(span) / log(10) - (span < 1 ? 1 : 0))
    f = span / e
    return (f <= 1.5 ? 1 : f <= 3.5 ? 2 : f <= 7.5 ? 5 : 10) * e
}
function floor(v,   i) { i = int(v); return i > v ? i - 1 : i }
function ceil(v,   i) { i = int(v); return i < v ? i + 1 : i }
function fmt(v) {
    if (v == int(v)) return sprintf("%d", v)
    return sprintf("%.3g", v)
}
function esc(s) { gsub(/&/, "\\&amp;", s); gsub(/</, "\\&lt;", s); return s }
function num(s) { return s ~ /^-?[0-9]+(\.[0-9]+)?([eE][-+]?[0-9]+)?$/ }
function X(v) { if (logx) v = log(v) / log(10); return ML + (v - x0) / (x1 - x0) * PW }
function Y(v) { return MT + PH - (v - y0) / (y1 - y0) * PH }

BEGIN {
    W = 720; H = 360; ML = 64; MR = 96; MT = 44; MB = 48
    PW = W - ML - MR; PH = H - MT - MB
    color[1] = "#257de0"; color[2] = "#f47230"
    if (mode == "") mode = "line"
    if (xscale == "") xscale = 1
    if (mode == "line") {
        ns = split(series, sp, ",")
        if (ns > 2) ns = 2
        for (s = 1; s <= ns; s++) { split(sp[s], kv, ":"); name[s] = kv[1]; col[s] = kv[2] }
    }
}

mode == "line" && NR > 1 && num($xcol) {
    if (!started) { xfirst = $xcol; started = 1 }
    for (s = 1; s <= ns; s++) if (num($(col[s]))) { k = ++n[s]; px[s, k] = ($xcol - xfirst) / xscale; py[s, k] = $(col[s]) + 0 }
}
mode == "cdf" && num($2) && (!logx || $2 > 0) {
    if (!(($1) in id)) { if (ns == 2) next; id[$1] = ++ns; name[ns] = $1 }
    s = id[$1]; vals[s, ++n[s]] = $2 + 0
}

END {
    if (mode == "cdf") {
        for (s = 1; s <= ns; s++) {
            m = n[s]; for (i = 1; i <= m; i++) tmp[i] = vals[s, i]
            qs(tmp, 1, m)
            step = m > 1000 ? m / 1000 : 1; k = 0
            for (r = 1; r <= m; r += step) { i = int(r); px[s, ++k] = tmp[i]; py[s, k] = i / m }
            if (px[s, k] != tmp[m]) { px[s, ++k] = tmp[m]; py[s, k] = 1 }
            n[s] = k; delete tmp
        }
        ylabel = "fraction of samples ≤ x"
    } else {
        for (s = 1; s <= ns; s++) if (n[s] > 3000) bin(s)
    }

    xmin = ymin = 1e300; xmax = ymax = -1e300
    for (s = 1; s <= ns; s++) for (k = 1; k <= n[s]; k++) {
        v = logx ? log(px[s, k]) / log(10) : px[s, k]
        if (v < xmin) xmin = v; if (v > xmax) xmax = v
        if (py[s, k] < ymin) ymin = py[s, k]; if (py[s, k] > ymax) ymax = py[s, k]
    }
    if (xmin > xmax) { xmin = 0; xmax = 1; ymin = 0; ymax = 1 }
    if (zero && ymin > 0) ymin = 0
    if (mode == "cdf") { ymin = 0; ymax = 1 }
    if (xmax == xmin) xmax = xmin + 1
    if (ymax == ymin) ymax = ymin + 1
    xs = logx ? 1 : nice((xmax - xmin) / 5); ys = nice((ymax - ymin) / 5)
    x0 = floor(xmin / xs) * xs; x1 = ceil(xmax / xs) * xs
    y0 = floor(ymin / ys) * ys; y1 = ceil(ymax / ys) * ys
    if (x1 == x0) x1 = x0 + xs
    if (y1 == y0) y1 = y0 + ys

    printf "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 %d %d\" width=\"%d\" height=\"%d\" font-family=\"system-ui, sans-serif\" font-size=\"12\">\n", W, H, W, H
    printf "<rect width=\"%d\" height=\"%d\" fill=\"#ffffff\"/>\n", W, H
    printf "<text x=\"%d\" y=\"22\" font-size=\"15\" font-weight=\"600\" fill=\"#191919\">%s</text>\n", ML, esc(title)
    for (v = y0; v <= y1 + ys / 2; v += ys) {
        printf "<line x1=\"%d\" x2=\"%d\" y1=\"%.1f\" y2=\"%.1f\" stroke=\"#e5e5e5\"/>\n", ML, ML + PW, Y(v), Y(v)
        printf "<text x=\"%d\" y=\"%.1f\" text-anchor=\"end\" fill=\"#666666\">%s</text>\n", ML - 6, Y(v) + 4, fmt(v)
    }
    for (v = x0; v <= x1 + xs / 2; v += xs) {
        xp = ML + (v - x0) / (x1 - x0) * PW
        printf "<line x1=\"%.1f\" x2=\"%.1f\" y1=\"%d\" y2=\"%d\" stroke=\"#e5e5e5\"/>\n", xp, xp, MT, MT + PH
        printf "<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\" fill=\"#666666\">%s</text>\n", xp, MT + PH + 16, logx ? fmt(10 ^ v) : fmt(v)
        if (logx && v < x1) for (m = 2; m <= 5; m += 3) {
            xp = ML + (v + log(m) / log(10) - x0) / (x1 - x0) * PW
            printf "<line x1=\"%.1f\" x2=\"%.1f\" y1=\"%d\" y2=\"%d\" stroke=\"#f0f0f0\"/>\n", xp, xp, MT, MT + PH
            printf "<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\" fill=\"#666666\">%s</text>\n", xp, MT + PH + 16, fmt(m * 10 ^ v)
        }
    }
    printf "<line x1=\"%d\" x2=\"%d\" y1=\"%d\" y2=\"%d\" stroke=\"#999999\"/>\n", ML, ML + PW, MT + PH, MT + PH
    printf "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\" fill=\"#666666\">%s</text>\n", ML + PW / 2, H - 10, esc(xlabel)
    printf "<text transform=\"translate(16 %d) rotate(-90)\" text-anchor=\"middle\" fill=\"#666666\">%s</text>\n", MT + PH / 2, esc(ylabel)
    for (s = 1; s <= ns; s++) {
        if (n[s] == 0) continue
        printf "<polyline fill=\"none\" stroke=\"%s\" stroke-width=\"2\" stroke-linejoin=\"round\" points=\"", color[s]
        for (k = 1; k <= n[s]; k++) printf "%.1f,%.1f ", X(px[s, k]), Y(py[s, k])
        printf "\"/>\n"
        if (ns > 1)
            printf "<text x=\"%.1f\" y=\"%.1f\" fill=\"#191919\">%s</text>\n", X(px[s, n[s]]) + 6, Y(py[s, n[s]]) + 4 + (s == 2 ? 12 : 0), esc(name[s])
    }
    if (ns > 1) {
        lx = ML + PW - 160
        for (s = 1; s <= ns; s++) {
            printf "<rect x=\"%d\" y=\"%d\" width=\"14\" height=\"4\" rx=\"2\" fill=\"%s\"/>\n", lx + (s - 1) * 80, 30, color[s]
            printf "<text x=\"%d\" y=\"%d\" fill=\"#191919\">%s</text>\n", lx + (s - 1) * 80 + 18, 35, esc(name[s])
        }
    }
    print "</svg>"
}

function bin(s,   lo, hi, b, k, nb, c, sx, sy, j) {
    lo = px[s, 1]; hi = px[s, n[s]]; nb = 1500
    if (hi <= lo) return
    for (k = 1; k <= n[s]; k++) { b = int((px[s, k] - lo) / (hi - lo) * (nb - 1)); c[b]++; sx[b] += px[s, k]; sy[b] += py[s, k] }
    j = 0
    for (b = 0; b < nb; b++) if (c[b] > 0) { j++; px[s, j] = sx[b] / c[b]; py[s, j] = sy[b] / c[b] }
    n[s] = j
}

function qs(a, lo, hi,   i, last, t) {
    if (lo >= hi) return
    t = a[lo]; a[lo] = a[int((lo + hi) / 2)]; a[int((lo + hi) / 2)] = t
    last = lo
    for (i = lo + 1; i <= hi; i++) if (a[i] < a[lo]) { last++; t = a[last]; a[last] = a[i]; a[i] = t }
    t = a[lo]; a[lo] = a[last]; a[last] = t
    qs(a, lo, last - 1); qs(a, last + 1, hi)
}
