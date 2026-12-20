// Connect Four AI - Clean WebAssembly Interface
// Game state managed in JavaScript, AI calculations in WASM

const ROWS = 6;
const COLS = 7;

// Game state managed in JavaScript
class Game {
    constructor() {
        this.pos1 = 0n;
        this.pos2 = 0n;
        this.mask = 0n;
        this.moves = 0;
        this.gameOver = false;
        this.winner = 0;
    }

    p1Turn() {
        return this.moves % 2 === 0;
    }

    curPos() {
        return this.p1Turn() ? this.pos1 : this.pos2;
    }

    canPlay(col) {
        if (col < 0 || col >= COLS) return false;
        const H = ROWS + 1;
        const top = 1n << BigInt((ROWS - 1) + col * H);
        return (this.mask & top) === 0n;
    }

    play(col) {
        if (!this.canPlay(col)) return false;
        
        const H = ROWS + 1;
        const bot = 1n << BigInt(col * H);
        const cmask = ((1n << BigInt(ROWS)) - 1n) << BigInt(col * H);
        const np = (this.mask + bot) & cmask;
        
        const wasP1Turn = this.p1Turn();
        if (wasP1Turn) {
            this.pos1 |= np;
        } else {
            this.pos2 |= np;
        }
        this.mask |= np;
        this.moves++;
        
        // Check for win - use the position of the player who just moved
        const curPos = wasP1Turn ? this.pos1 : this.pos2;
        if (this.hasWon(curPos)) {
            this.gameOver = true;
            this.winner = wasP1Turn ? 1 : 2;
            return true;
        }
        
        if (this.moves >= ROWS * COLS) {
            this.gameOver = true;
            this.winner = 3;
        }
        
        return false;
    }

    hasWon(pos) {
        const H = BigInt(ROWS + 1);
        let m;
        m = pos & (pos >> H);
        if (m & (m >> (2n * H))) return true;
        m = pos & (pos >> (H + 1n));
        if (m & (m >> (2n * (H + 1n)))) return true;
        m = pos & (pos >> (H - 1n));
        if (m & (m >> (2n * (H - 1n)))) return true;
        m = pos & (pos >> 1n);
        if (m & (m >> 2n)) return true;
        return false;
    }

    cell(row, col) {
        const H = ROWS + 1;
        const bit = 1n << BigInt(col * H + (ROWS - 1 - row));
        if (this.pos1 & bit) return 1;
        if (this.pos2 & bit) return 2;
        return 0;
    }

    reset() {
        this.pos1 = 0n;
        this.pos2 = 0n;
        this.mask = 0n;
        this.moves = 0;
        this.gameOver = false;
        this.winner = 0;
    }
}

// AI runs in a dedicated worker so deep searches never block the UI thread.
class ConnectFourAI {
    constructor() {
        this.worker = null;
        this.initialized = false;
        this.initializing = null;
        this.nextRequestId = 1;
        this.pending = new Map();
    }

    init() {
        if (this.initializing) return this.initializing;

        this.initializing = new Promise((resolve, reject) => {
            if (typeof Worker === 'undefined') {
                reject(new Error('Web Workers are not supported by this browser'));
                return;
            }

            try {
                this.worker = new Worker('ai-worker.js');
                this.worker.addEventListener('message', (event) => {
                    const message = event.data || {};

                    if (message.type === 'ready') {
                        this.initialized = true;
                        resolve();
                        return;
                    }

                    if (message.type === 'init-error') {
                        const error = new Error(message.error || 'WASM worker initialization failed');
                        this.fail(error);
                        reject(error);
                        return;
                    }

                    const pending = this.pending.get(message.id);
                    if (!pending) return;
                    this.pending.delete(message.id);

                    if (message.type === 'move') {
                        pending.resolve(message.col);
                    } else {
                        pending.reject(new Error(message.error || 'WASM worker request failed'));
                    }
                });

                this.worker.addEventListener('error', (event) => {
                    const error = new Error(event.message || 'AI worker crashed');
                    this.fail(error);
                    reject(error);
                });

                this.worker.postMessage({ type: 'init' });
            } catch (error) {
                this.fail(error);
                reject(error);
            }
        });

        return this.initializing;
    }

    fail(error) {
        this.initialized = false;
        for (const pending of this.pending.values()) pending.reject(error);
        this.pending.clear();
        if (this.worker) this.worker.terminate();
        this.worker = null;
    }

    getBestMove(game) {
        if (!this.initialized || !this.worker) {
            return Promise.reject(new Error('AI worker is not initialized'));
        }

        const id = this.nextRequestId++;
        return new Promise((resolve, reject) => {
            this.pending.set(id, { resolve, reject });
            try {
                this.worker.postMessage({
                    type: 'best-move',
                    id,
                    pos1: game.pos1.toString(),
                    pos2: game.pos2.toString(),
                    mask: game.mask.toString(),
                    moves: game.moves
                });
            } catch (error) {
                this.pending.delete(id);
                reject(error);
            }
        });
    }

    destroy() {
        this.fail(new Error('AI worker terminated'));
        this.initializing = null;
    }
}

// UI Controller
class GameController {
    constructor() {
        this.game = new Game();
        this.ai = new ConnectFourAI();
        this.humanIsP1 = true;
        this.gameOver = false;
        this.aiMoveTimer = null;
        this.gameGeneration = 0;
        this.initUI();
        
        // Initialize WASM AI
        this.ai.init().then(() => {
            document.getElementById('loading').classList.add('hidden');
            console.log('WASM AI worker initialized');
            if (!this.humanIsP1 && this.game.moves === 0) this.scheduleAIMove();
        }).catch((error) => {
            console.error('WASM initialization failed:', error);
            document.getElementById('loading').classList.add('hidden');
            this.turnInfo.textContent = 'AI unavailable — reload to retry';
        });
    }

    initUI() {
        this.board = document.getElementById('board');
        this.columnButtons = document.getElementById('column-buttons');
        this.turnInfo = document.getElementById('turn-info');
        this.newGameBtn = document.getElementById('new-game-btn');
        this.orderBtn = document.getElementById('order-btn');
        
        this.createBoard();
        this.createColumnButtons();
        
        this.newGameBtn.addEventListener('click', () => this.newGame());
        this.orderBtn.addEventListener('click', () => this.toggleOrder());
    }

    createBoard() {
        this.board.innerHTML = '';
        for (let r = 0; r < ROWS; r++) {
            for (let c = 0; c < COLS; c++) {
                const cell = document.createElement('div');
                cell.className = 'cell empty';
                cell.dataset.row = r;
                cell.dataset.col = c;
                cell.addEventListener('click', () => this.handleCellClick(c));
                this.board.appendChild(cell);
            }
        }
    }

    createColumnButtons() {
        this.columnButtons.innerHTML = '';
        for (let c = 0; c < COLS; c++) {
            const btn = document.createElement('button');
            btn.className = 'column-btn';
            btn.textContent = c + 1;
            btn.addEventListener('click', () => this.handleCellClick(c));
            this.columnButtons.appendChild(btn);
        }
    }

    handleCellClick(col) {
        if (this.game.gameOver) return;
        
        const humanTurn = (this.game.moves % 2 === 0) === this.humanIsP1;
        if (!humanTurn) return;
        
        if (!this.game.canPlay(col)) return;
        
        this.makeMove(col);
        
        if (!this.game.gameOver) {
            this.scheduleAIMove();
        }
    }

    makeMove(col) {
        const won = this.game.play(col);
        this.updateBoard();
        
        if (this.game.gameOver) {
            if (this.game.winner === 1) {
                // Player 1 won
                const winner = this.humanIsP1 ? 'You' : 'AI';
                this.turnInfo.textContent = `${winner} win!`;
            } else if (this.game.winner === 2) {
                // Player 2 won
                const winner = this.humanIsP1 ? 'AI' : 'You';
                this.turnInfo.textContent = `${winner} win!`;
            } else {
                this.turnInfo.textContent = 'Draw!';
            }
        } else {
            const humanTurn = (this.game.moves % 2 === 0) === this.humanIsP1;
            this.turnInfo.textContent = humanTurn ? 'Your turn' : 'AI thinking...';
        }
    }

    scheduleAIMove() {
        if (this.aiMoveTimer !== null) clearTimeout(this.aiMoveTimer);
        this.aiMoveTimer = setTimeout(() => {
            this.aiMoveTimer = null;
            this.aiMove();
        }, 50);
    }

    async aiMove() {
        if (this.game.gameOver) return;
        const generation = this.gameGeneration;

        try {
            // init() is shared with the startup path and resolves only when WASM and assets are ready.
            await this.ai.init();
            if (generation !== this.gameGeneration || this.game.gameOver) return;

            const col = await this.ai.getBestMove(this.game);
            // A new game/order change may have happened while the worker was searching.
            if (generation !== this.gameGeneration || this.game.gameOver) return;

            if (!Number.isInteger(col) || col < 0 || col >= COLS || !this.game.canPlay(col)) {
                throw new Error('AI returned an invalid move');
            }
            this.makeMove(col);
        } catch (error) {
            if (generation === this.gameGeneration && !this.game.gameOver) {
                console.error('AI move failed:', error);
                this.turnInfo.textContent = 'AI unavailable — reload to retry';
            }
        }
    }

    updateBoard() {
        const cells = this.board.querySelectorAll('.cell');
        for (let r = 0; r < ROWS; r++) {
            for (let c = 0; c < COLS; c++) {
                const cell = cells[r * COLS + c];
                const value = this.game.cell(r, c);
                cell.className = 'cell';
                cell.textContent = '';
                if (value === 0) {
                    cell.classList.add('empty');
                } else if (value === 1) {
                    cell.classList.add('player1');
                    cell.textContent = 'O';
                } else {
                    cell.classList.add('player2');
                    cell.textContent = 'X';
                }
            }
        }
    }

    newGame() {
        this.gameGeneration++;
        if (this.aiMoveTimer !== null) {
            clearTimeout(this.aiMoveTimer);
            this.aiMoveTimer = null;
        }
        this.game.reset();
        this.updateBoard();
        this.turnInfo.textContent = this.humanIsP1 ? 'Your turn' : 'AI thinking...';
        
        if (!this.humanIsP1) {
            this.scheduleAIMove();
        }
    }

    toggleOrder() {
        this.humanIsP1 = !this.humanIsP1;
        this.orderBtn.textContent = this.humanIsP1 ? 'Go Second' : 'Go First';
        this.newGame();
    }
}

// Initialize game when DOM is ready
document.addEventListener('DOMContentLoaded', () => {
    new GameController();
});
