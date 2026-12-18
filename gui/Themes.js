// Chat colour themes: background gradient, a line pattern and bubble colours.

.pragma library

var list = [
    {id:"forest", title:QT_TR_NOOP("Forest"), emoji:"🌿", pattern:"leaf",
     light:{from:"#d3ead0", to:"#a6d3b6", mine:"#2f8a55", theirs:"#ffffff"},
     dark:{from:"#13241a", to:"#1d382b", mine:"#2a774a", theirs:"#26302a"}},
    {id:"ocean", title:QT_TR_NOOP("Ocean"), emoji:"🐚", pattern:"wave",
     light:{from:"#cde6f8", to:"#a3bdf1", mine:"#2d6bd2", theirs:"#ffffff"},
     dark:{from:"#0f1e33", to:"#1a2b54", mine:"#2a60c2", theirs:"#232b3a"}},
    {id:"sunset", title:QT_TR_NOOP("Sunset"), emoji:"🌇", pattern:"sun",
     light:{from:"#ffdcbf", to:"#f4abbe", mine:"#cf512d", theirs:"#ffffff"},
     dark:{from:"#2d1a16", to:"#38192a", mine:"#b0452a", theirs:"#352529"}},
    {id:"lavender", title:QT_TR_NOOP("Lavender"), emoji:"🪻", pattern:"flower",
     light:{from:"#e6d8fb", to:"#c6d2f6", mine:"#774dd3", theirs:"#ffffff"},
     dark:{from:"#1f1733", to:"#1a1f3c", mine:"#6643bd", theirs:"#2a2637"}},
    {id:"citrus", title:QT_TR_NOOP("Citrus"), emoji:"🍋", pattern:"ring",
     light:{from:"#f5f1c4", to:"#cbe9c5", mine:"#b9700b", theirs:"#ffffff"},
     dark:{from:"#29281a", to:"#1c2b1d", mine:"#9c600a", theirs:"#2d2c22"}},
    {id:"night", title:QT_TR_NOOP("Night"), emoji:"🔭", pattern:"star",
     light:{from:"#ccd2e8", to:"#adb4d8", mine:"#3f4b96", theirs:"#ffffff"},
     dark:{from:"#0c0f1f", to:"#1a1433", mine:"#4a4fb0", theirs:"#22223a"}}
]

function find(id) {
    for (var i = 0; i < list.length; ++i)
        if (list[i].id === id) return list[i]
    return null
}

function colors(theme, dark) {
    return theme ? (dark ? theme.dark : theme.light) : null
}

// Same layout for the same size, so the pattern does not jump on repaint.
function random(seed) {
    var state = seed
    return function() {
        state = (state * 1103515245 + 12345) % 2147483648
        return state / 2147483648
    }
}

function shape(ctx, kind, s) {
    ctx.beginPath()
    if (kind === "leaf") {
        ctx.moveTo(0, -s); ctx.quadraticCurveTo(s * .85, 0, 0, s); ctx.quadraticCurveTo(-s * .85, 0, 0, -s)
        ctx.moveTo(0, -s * .7); ctx.lineTo(0, s * .8)
    } else if (kind === "wave") {
        ctx.moveTo(-s, 0)
        ctx.bezierCurveTo(-s * .6, -s * .6, -s * .2, -s * .6, 0, 0)
        ctx.bezierCurveTo(s * .2, s * .6, s * .6, s * .6, s, 0)
        ctx.moveTo(-s, s * .5)
        ctx.bezierCurveTo(-s * .6, -s * .1, -s * .2, -s * .1, 0, s * .5)
        ctx.bezierCurveTo(s * .2, s * 1.1, s * .6, s * 1.1, s, s * .5)
    } else if (kind === "sun") {
        ctx.arc(0, 0, s * .42, 0, 2 * Math.PI)
        for (var r = 0; r < 8; ++r) {
            var a = r * Math.PI / 4
            ctx.moveTo(Math.cos(a) * s * .62, Math.sin(a) * s * .62)
            ctx.lineTo(Math.cos(a) * s * .95, Math.sin(a) * s * .95)
        }
    } else if (kind === "flower") {
        for (var p = 0; p < 5; ++p) {
            var b = p * 2 * Math.PI / 5
            ctx.moveTo(Math.cos(b) * s * .5 + s * .32, Math.sin(b) * s * .5)
            ctx.arc(Math.cos(b) * s * .5, Math.sin(b) * s * .5, s * .32, 0, 2 * Math.PI)
        }
        ctx.moveTo(s * .16, 0)
        ctx.arc(0, 0, s * .16, 0, 2 * Math.PI)
    } else if (kind === "ring") {
        ctx.arc(0, 0, s * .6, 0, 2 * Math.PI)
        ctx.moveTo(s * .28, 0)
        ctx.arc(0, 0, s * .28, 0, 2 * Math.PI)
    } else if (kind === "star") {
        for (var k = 0; k < 10; ++k) {
            var c = -Math.PI / 2 + k * Math.PI / 5, len = k % 2 ? s * .42 : s
            if (k === 0) ctx.moveTo(Math.cos(c) * len, Math.sin(c) * len)
            else ctx.lineTo(Math.cos(c) * len, Math.sin(c) * len)
        }
        ctx.closePath()
    }
    ctx.stroke()
}

// `fill` ({from, to}) and `radius` draw a rounded preview card in one canvas.
function paint(ctx, kind, width, height, ink, scale, fill, radius) {
    ctx.reset()
    if (radius) {
        ctx.beginPath()
        ctx.roundedRect(0, 0, width, height, radius, radius)
        ctx.clip()
    }
    if (fill) {
        var gradient = ctx.createLinearGradient(0, 0, width * .3, height)
        gradient.addColorStop(0, fill.from)
        gradient.addColorStop(1, fill.to)
        ctx.fillStyle = gradient
        ctx.fillRect(0, 0, width, height)
    }
    if (!kind) return
    ctx.strokeStyle = ink
    ctx.lineWidth = 1.4 * scale
    ctx.lineJoin = "round"; ctx.lineCap = "round"
    var cell = 66 * scale, next = random(7)
    for (var y = 0; y < height + cell; y += cell)
        for (var x = 0; x < width + cell; x += cell) {
            ctx.save()
            ctx.translate(x + next() * cell * .7, y + next() * cell * .7)
            ctx.rotate(next() * 2 * Math.PI)
            shape(ctx, kind, (9 + next() * 6) * scale)
            ctx.restore()
        }
}
