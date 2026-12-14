.pragma library
.import "lang/ru.js" as Ru
.import "lang/es.js" as Es

var DICTS = { ru: Ru.strings, es: Es.strings };

function code() {
    if (Qt.uiLanguage !== "")
        return Qt.uiLanguage;
    var name = Qt.locale().name || "en";
    var sep = name.indexOf("_");
    return sep >= 0 ? name.slice(0, sep) : name;
}

function tr(text) {
    if (typeof text !== "string")
        return text;
    var dict = DICTS[code()];
    return (dict && Object.prototype.hasOwnProperty.call(dict, text)) ? dict[text] : text;
}

function locale() {
    return Qt.uiLanguage !== "" ? Qt.locale(Qt.uiLanguage) : Qt.locale();
}
