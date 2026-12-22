/**
 * JS side of Pandora's UIBridge (ui_bridge.hpp): named JSON messages between the game and its
 * web UI. Import it by path from the game's webapp.
 *
 * C++ UIBridge::Emit(name, json) → handlers registered with pandora.on(name, cb).
 * pandora.call(name, payload) → the C++ handler registered with UIBridge::On(name, fn).
 *
 * Web: calls go through the embind function Module.pandoraInvoke.
 * Native (PANDORA_WEB_UI): the CEF host defines __pandora.native and __pandora.invoke before the
 * page loads, and holds its events until this module tells it it's listening.
 */

type Handler = (payload: unknown) => void;

interface PandoraGlobal {
	// Called by C++ with the event name and its payload as a JSON string.
	dispatch?: (name: string, payloadJson: string) => void;
	// Set by the native host: running inside the game rather than a browser.
	native?: boolean;
	// Set by the native host: sends a call to the game.
	invoke?: (name: string, payloadJson: string) => void;
}

type PandoraWindow = typeof globalThis & {
	__pandora?: PandoraGlobal;
	Module?: { pandoraInvoke?: (name: string, payloadJson: string) => void };
};

const handlers = new Map<string, Set<Handler>>();
// The latest event of each name that arrived before anything listened for it, for the first listener.
const unheard = new Map<string, unknown>();
const global = globalThis as PandoraWindow;

global.__pandora ??= {};
global.__pandora.dispatch = (name, payloadJson) => {
	const payload: unknown = JSON.parse(payloadJson);
	const listeners = handlers.get(name);
	if (!listeners?.size) {
		unheard.set(name, payload);
		return;
	}
	for (const handler of listeners) {
		handler(payload);
	}
};
global.__pandora.invoke?.('__pandoraReady', 'null');

/** True inside the native game (CEF), false in a browser. */
export const isNative = global.__pandora.native === true;

export const pandora = {
	/** Listens for a game event. Returns a function that removes the listener. */
	on<T = unknown>(name: string, callback: (payload: T) => void): () => void {
		const handler = callback as Handler;
		const set = handlers.get(name) ?? new Set<Handler>();
		handlers.set(name, set.add(handler));
		if (unheard.has(name)) {
			const payload = unheard.get(name);
			unheard.delete(name);
			handler(payload);
		}
		return () => void set.delete(handler);
	},

	/** Calls a game handler. Dropped if the game hasn't loaded yet. */
	call(name: string, payload: unknown = null): void {
		const payloadJson = JSON.stringify(payload);
		if (global.__pandora?.invoke) {
			global.__pandora.invoke(name, payloadJson);
		} else {
			global.Module?.pandoraInvoke?.(name, payloadJson);
		}
	}
};
