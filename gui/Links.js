// Clickable web links in message text.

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
        if (".,;:!?'»".includes(c)) { --end; continue }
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

// Rich text with the same characters as `text`, so selection offsets stay valid.
function html(text, color) {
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
    out += escape(text.slice(last))
    return '<span style="white-space:pre-wrap">' + out.replace(/\r\n?/g, "\n").replace(/\n/g, "<br>") + "</span>"
}

function safe(link) {
    return /^(https?:\/\/|mailto:)/i.test(link)
}
