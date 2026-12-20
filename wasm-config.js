// Emscripten runtime configuration. Keep this file before connect4_clean.js.
var Module = {
    locateFile: function (file) {
        return file;
    },
    noInitialRun: true
};
