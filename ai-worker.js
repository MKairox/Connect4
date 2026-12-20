// Dedicated Connect Four WASM worker. All CPU-heavy search stays off the UI thread.
let wasmModule = null;
let wasmReady = null;
let malloc = null;
let free = null;
let loadBookFromMemory = null;
let loadCacheFromMemory = null;
let getBestMove = null;
let getLastSearchNodes = null;

async function readBoundedAsset(url, maxBytes) {
    const response = await fetch(url, { cache: 'force-cache' });
    if (!response.ok) throw new Error(`Asset request failed: ${url} (${response.status})`);

    const declared = Number(response.headers.get('content-length'));
    if (Number.isFinite(declared) && declared > maxBytes) {
        throw new Error(`Asset too large: ${url}`);
    }

    if (!response.body || !response.body.getReader) {
        const data = new Uint8Array(await response.arrayBuffer());
        if (data.byteLength > maxBytes) throw new Error(`Asset too large: ${url}`);
        return data;
    }

    const reader = response.body.getReader();
    const chunks = [];
    let total = 0;
    try {
        while (true) {
            const { done, value } = await reader.read();
            if (done) break;
            total += value.byteLength;
            if (total > maxBytes) {
                await reader.cancel();
                throw new Error(`Asset too large: ${url}`);
            }
            chunks.push(value);
        }
    } finally {
        reader.releaseLock();
    }

    const result = new Uint8Array(total);
    let offset = 0;
    for (const chunk of chunks) {
        result.set(chunk, offset);
        offset += chunk.byteLength;
    }
    return result;
}

async function loadAssetIntoWasm(url, limit, loader) {
    const bytes = await readBoundedAsset(url, limit);
    if (!bytes.length) return false;

    const ptr = malloc(bytes.length);
    if (!ptr) throw new Error(`WASM allocation failed: ${url}`);
    try {
        // Refresh HEAPU8 after allocation because memory growth can replace the view.
        if (ptr + bytes.length > wasmModule.HEAPU8.length) throw new Error('WASM heap bounds check failed');
        wasmModule.HEAPU8.set(bytes, ptr);
        if (loader(ptr, bytes.length) !== 1) throw new Error(`Invalid asset: ${url}`);
        return true;
    } finally {
        free(ptr);
    }
}

function resultsToAssetStatus() {
    return wasmAssetStatus;
}

let wasmAssetStatus = null;

async function initialize() {
    if (wasmReady) return wasmReady;
    wasmReady = (async () => {
        // Install runtime hooks before loading Emscripten glue; noInitialRun prevents main().
        let resolveRuntime;
        let rejectRuntime;
        const runtimeReady = new Promise((resolve, reject) => {
            resolveRuntime = resolve;
            rejectRuntime = reject;
        });
        self.Module = {
            onRuntimeInitialized: () => resolveRuntime(),
            onAbort: (reason) => rejectRuntime(new Error(String(reason || 'WASM runtime aborted')))
        };
        importScripts('wasm-config.js', 'connect4_clean.js');
        await runtimeReady;

        wasmModule = self.Module;
        const cwrap = wasmModule.cwrap;
        malloc = cwrap('malloc', 'number', ['number']);
        free = cwrap('free', null, ['number']);
        loadBookFromMemory = cwrap('load_book_from_memory', 'number', ['number', 'number']);
        loadCacheFromMemory = cwrap('load_cache_from_memory', 'number', ['number', 'number']);
        // Search-node telemetry is optional: older committed WASM builds do not export it.
        // It must never prevent the engine itself from initializing.
        try {
            getLastSearchNodes = cwrap('get_last_search_nodes', 'number', []);
        } catch (error) {
            getLastSearchNodes = null;
            console.warn('WASM build has no search-node telemetry export:', error.message || error);
        }
        getBestMove = cwrap('get_best_move', 'number',
            ['number', 'number', 'number', 'number', 'number', 'number', 'number']);

        cwrap('init_ai', null, [])();

        // Load both independent assets concurrently; failures degrade to solver-only mode.
        const results = await Promise.allSettled([
            loadAssetIntoWasm('7x6.book', 48 * 1024 * 1024, loadBookFromMemory),
            loadAssetIntoWasm('opening_override.bin', 8 * 1024 * 1024, loadCacheFromMemory)
        ]);
        const assetStatus = results.map((result) => result.status === 'fulfilled'
            ? { loaded: result.value === true }
            : { loaded: false, error: result.reason?.message || String(result.reason) });
        wasmAssetStatus = assetStatus;
        console.info('WASM assets:', assetStatus);
        self.postMessage({ type: 'worker-assets', assets: assetStatus });
    })();
    return wasmReady;
}

function split64(value) {
    const n = BigInt(value);
    return [Number(n & 0xffffffffn), Number((n >> 32n) & 0xffffffffn)];
}

self.addEventListener('message', async (event) => {
    const message = event.data || {};
    if (message.type === 'init') {
        try {
            await initialize();
            self.postMessage({ type: 'ready', assets: resultsToAssetStatus() });
        } catch (error) {
            self.postMessage({ type: 'init-error', error: error.message || String(error) });
        }
        return;
    }

    if (message.type !== 'best-move') return;
    try {
        await initialize();
        const p1 = split64(message.pos1);
        const p2 = split64(message.pos2);
        const mask = split64(message.mask);
        const moves = Number(message.moves);
        if (!Number.isInteger(moves) || moves < 0 || moves > 42) throw new Error('Invalid move count');

        const startedAt = performance.now();
        const col = getBestMove(p1[0], p1[1], p2[0], p2[1], mask[0], mask[1], moves);
        const elapsedMs = performance.now() - startedAt;
        const nodes = getLastSearchNodes ? getLastSearchNodes() : null;
        self.postMessage({ type: 'move', id: message.id, col, elapsedMs, nodes });
    } catch (error) {
        self.postMessage({ type: 'error', id: message.id, error: error.message || String(error) });
    }
});
