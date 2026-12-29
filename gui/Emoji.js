// Skype for Business emoticon shortcuts.

.pragma library
var codes = {"y": "👍", "n": "👎", "h": "😎", "l": "❤️", "u": "💔", "k": "💋", "*": "⭐", "^": "🎂", "8": "🎵", "#": "☀️", "@": "🐱", "&": "🐶", "pi": "🍕", "mo": "💰", "ph": "📞", "mp": "📱", "co": "💻", "um": "☂️", "ip": "🏝️", "sn": "🐌", "tu": "🐢", "pl": "🍽️", "so": "⚽", "ap": "✈️", "au": "🚗", "st": "🌧️", "li": "⚡", "bah": "🐑", "nah": "🐐", "clap": "👏", "smile": "🙂", "sad": "🙁", "wink": "😉", "laugh": "😄", "cool": "😎", "cry": "😢", "angry": "😠", "heart": "❤️", "like": "👍", "yes": "👍", "ok": "👌", "hi": "👋", "wave": "👋", "coffee": "☕", "beer": "🍺", "cake": "🎂", "gift": "🎁", "flower": "🌹", "star": "⭐", "facepalm": "🤦", "think": "🤔", "rofl": "🤣", "lol": "😂"}
var faces = {":'(": "😢", ":-)": "🙂", ":)": "🙂", ":-(": "🙁", ":(": "🙁", ";-)": "😉", ";)": "😉", ":-d": "😃", ":d": "😃", ":-p": "😛", ":p": "😛", ":-o": "😮", ":o": "😮", ":-|": "😐", ":|": "😐", ":-s": "😕", ":s": "😕", ":-$": "😳", ":$": "😳", ":-@": "😠", ":@": "😠", "8-)": "😎", "8-|": "🤓", "<3": "❤️", "</3": "💔", ":-*": "😘", ":*": "😘", "^_^": "😊"}
// Without a shortcut: only in the list to choose from.
var more = ["🙄", "🤷", "🙈", "🙉", "🙊", "💩"]
var all = Array.from(new Set(Object.values(codes).concat(Object.values(faces),more)))
function render(s) {
    return s.replace(/\(([a-z0-9*^#%@&]{1,8})\)/gi,(v,k)=>Object.prototype.hasOwnProperty.call(codes,k.toLowerCase())?codes[k.toLowerCase()]:v)
        .replace(/(^|[^:/0-9a-z])(:'?\(|[:;8]-?[)(dpo|s$@*]|<\/?3|\^_\^)(?=$|\s|[.,!?)])/gi,(v,p,k)=>p+(faces[k.toLowerCase()]||k))
}
