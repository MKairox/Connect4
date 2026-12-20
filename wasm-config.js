// Shared Emscripten configuration. Merge so worker-installed callbacks survive.
var Module = (typeof Module !== 'undefined' && Module) ? Module : {};
Module.locateFile = function (file) {
    return file;
};
Module.noInitialRun = true;
