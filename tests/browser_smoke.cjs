const assert = require('node:assert/strict');
const path = require('node:path');
const { chromium } = require(path.join(process.env.PLAYWRIGHT_NODE_MODULES || '', 'playwright'));

(async () => {
    const browser = await chromium.launch({ headless: true });
    const page = await browser.newPage();
    const pageErrors = [];
    const browserConsole = [];
    const failedRequests = [];
    page.on('pageerror', error => pageErrors.push(error.message));
    page.on('console', message => browserConsole.push(`page ${message.type()}: ${message.text()}`));
    page.on('requestfailed', request => failedRequests.push(`${request.url()}: ${request.failure()?.errorText || 'failed'}`));
    page.on('worker', worker => {
        worker.on('console', message => browserConsole.push(`worker ${message.type()}: ${message.text()}`));
        worker.on('pageerror', error => pageErrors.push(`worker: ${error.message}`));
    });

    try {
        await page.goto('http://127.0.0.1:4173/', { waitUntil: 'networkidle' });
        await page.waitForFunction(
            () => document.querySelector('#loading')?.classList.contains('hidden'),
            null,
            { timeout: 60000 }
        );

        const startupText = await page.locator('#turn-info').textContent();
        if (/unavailable|failed/i.test(startupText || '')) {
            throw new Error(`AI startup failed: ${startupText}\\nConsole: ${browserConsole.join('\\n')}\\nPage errors: ${pageErrors.join('\\n')}\\nFailed requests: ${failedRequests.join('\\n')}`);
        }

        // Human opens in the fourth column; the worker must answer with a legal move.
        await page.locator('#column-buttons .column-btn').nth(3).click();
        try {
            await page.waitForFunction(
                () => document.querySelectorAll('.cell.player1').length === 1 &&
                      document.querySelectorAll('.cell.player2').length === 1,
                null,
                { timeout: 30000 }
            );
        } catch (error) {
            const status = await page.locator('#turn-info').textContent();
            const playerCounts = await page.evaluate(() => ({ p1: document.querySelectorAll('.cell.player1').length, p2: document.querySelectorAll('.cell.player2').length }));
            throw new Error(`AI did not answer the first move (status: ${status}, cells: ${JSON.stringify(playerCounts)})\\nConsole: ${browserConsole.join('\\n')}\\nPage errors: ${pageErrors.join('\\n')}\\nFailed requests: ${failedRequests.join('\\n')}\\nOriginal: ${error.message}`);
        }

        // Reset while keeping the worker alive.
        await page.locator('#new-game-btn').click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1, .cell.player2').length === 0,
            null,
            { timeout: 10000 }
        );

        // Switch sides: AI must make the opening move autonomously.
        await page.locator('#order-btn').click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1, .cell.player2').length === 1,
            null,
            { timeout: 30000 }
        );

        await page.locator('#new-game-btn').click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1, .cell.player2').length === 0,
            null,
            { timeout: 10000 }
        );

        assert.deepEqual(pageErrors, [], `Browser runtime errors: ${pageErrors.join('; ')}\\nConsole: ${browserConsole.join('\\n')}\\nFailed requests: ${failedRequests.join('\\n')}`);
        console.log('Browser smoke test passed: WASM worker, human move, AI reply, reset, AI-first.');
    } finally {
        await browser.close();
    }
})().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
