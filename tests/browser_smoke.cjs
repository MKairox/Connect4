const assert = require('node:assert/strict');
const path = require('node:path');
const { chromium } = require(path.join(process.env.PLAYWRIGHT_NODE_MODULES || '', 'playwright'));

(async () => {
    const browser = await chromium.launch({ headless: true });
    const page = await browser.newPage();
    const pageErrors = [];
    page.on('pageerror', error => pageErrors.push(error.message));

    try {
        await page.goto('http://127.0.0.1:4173/', { waitUntil: 'networkidle' });
        await page.waitForFunction(
            () => document.querySelector('#loading')?.classList.contains('hidden'),
            { timeout: 60000 }
        );

        const startupText = await page.locator('#turn-info').textContent();
        assert.ok(!/unavailable|failed/i.test(startupText || ''), `AI startup failed: ${startupText}`);

        // Human opens in the fourth column; the worker must answer with a legal move.
        await page.locator('#column-buttons .column-btn').nth(3).click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1').length === 1 &&
                  document.querySelectorAll('.cell.player2').length === 1,
            { timeout: 30000 }
        );

        // Reset while keeping the worker alive.
        await page.locator('#new-game-btn').click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1, .cell.player2').length === 0
        );

        // Switch sides: AI must make the opening move autonomously.
        await page.locator('#order-btn').click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1, .cell.player2').length === 1,
            { timeout: 30000 }
        );

        await page.locator('#new-game-btn').click();
        await page.waitForFunction(
            () => document.querySelectorAll('.cell.player1, .cell.player2').length === 0
        );

        assert.deepEqual(pageErrors, [], `Browser runtime errors: ${pageErrors.join('; ')}`);
        console.log('Browser smoke test passed: WASM worker, human move, AI reply, reset, AI-first.');
    } finally {
        await browser.close();
    }
})().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
