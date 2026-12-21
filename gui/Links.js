// Clickable web links and text styles in message text.

.pragma library

var pattern = /\b(?:https?:\/\/|www\.)[^\s<>"]+/gi

function escape(s) {
    return s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;")
}

// Trailing punctuation belongs to the sentence, not the address; a closing
// bracket stays when the address itself opened one.
function trim(url) {
    let end = url.length
    while (end > 0) {
        const c = url[end - 1]
        if (".,;:!?'»*".includes(c)) { --end; continue }
        if (c === ")" && url.slice(0, end).split("(").length <= url.slice(0, end).split(")").length - 1) { --end; continue }
        if (c === "]" && url.slice(0, end).split("[").length <= url.slice(0, end).split("]").length - 1) { --end; continue }
        break
    }
    return url.slice(0, end)
}

function has(text) {
    pattern.lastIndex = 0
    return pattern.test(text)
}

// Bold *text* or **text**, italic _text_, underline __text__, strikethrough ~text~, within one line,
// the marks at word edges (so file_name_here and 2*3*4 stay as they are).
var marks = /(^|[\s(\[{"'«„—–-])(\*\*|__|~~|\*|_|~)(?!\s)([^\n]*?[^\s\n])\2(?=$|[\s.,;:!?)\]}"'»…—–-])/m

// The text with its style marks taken off.
function plain(text) {
    const every = new RegExp(marks.source, "gm")
    let before
    do { before = text; text = text.replace(every, "$1$3") } while (text !== before)
    return text
}

function formatted(text) {
    return marks.test(text)
}

function linked(text, color) {
    let out = "", last = 0, match
    pattern.lastIndex = 0
    while ((match = pattern.exec(text)) !== null) {
        const url = trim(match[0])
        if (!url.length) continue
        out += escape(text.slice(last, match.index))
        const href = /^www\./i.test(url) ? "https://" + url : url
        out += '<a href="' + escape(href) + '" style="color:' + color + '; text-decoration:underline">' + escape(url) + "</a>"
        last = match.index + url.length
        pattern.lastIndex = last
    }
    return out + escape(text.slice(last))
}

function styled(text, color) {
    let out = "", rest = text, match
    while ((match = marks.exec(rest)) !== null) {
        out += linked(rest.slice(0, match.index + match[1].length), color)
        const tag = match[2][0] === "*" ? "b" : match[2][0] === "~" ? "s" : match[2] === "__" ? "u" : "i"
        out += "<" + tag + ">" + styled(match[3], color) + "</" + tag + ">"
        rest = rest.slice(match.index + match[0].length)
    }
    return out + linked(rest, color)
}

// Rich text for a message: links, bold, italic, underline and strikethrough (without their marks).
function html(text, color) {
    return '<span style="white-space:pre-wrap">' + styled(text, color).replace(/\r\n?/g, "\n").replace(/\n/g, "<br>") + "</span>"
}

function safe(link) {
    return /^(https?:\/\/|mailto:)/i.test(link)
}
