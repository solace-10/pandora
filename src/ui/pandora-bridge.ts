/**
 * JS side of Pandora's UIBridge (ui_bridge.hpp): named JSON messages between the game and its
 * web UI. Import it by path from the game's webapp.
 *
 * C++ UIBridge::Emit(name, json) → handlers registered with pandora.on(name, cb).
 * pandora.call(name, payload) → the C++ handler registered with UIBridge::On(name, fn).
 */

type Handler = (payload: unknown) => void;

interface PandoraGlobal {
	// Called by C++ with the event name and its payload as a JSON string.
	dispatch?: (name: string, payloadJson: string) => void;
}

type PandoraWindow = typeof globalThis & {
	__pandora?: PandoraGlobal;
	Module?: { pandoraInvoke?: (name: string, payloadJson: string) => void };
};

const handlers = new Map<string, Set<Handler>>();
const global = globalThis as PandoraWindow;

global.__pandora ??= {};
global.__pandora.dispatch = (name, payloadJson) => {
	const payload: unknown = JSON.parse(payloadJson);
	for (const handler of handlers.get(name) ?? []) {
		handler(payload);
	}
};

export const pandora = {
	/** Listens for a game event. Returns a function that removes the listener. */
	on<T = unknown>(name: string, callback: (payload: T) => void): () => void {
		const handler = callback as Handler;
		const set = handlers.get(name) ?? new Set<Handler>();
		handlers.set(name, set.add(handler));
		return () => void set.delete(handler);
	},

	/** Calls a game handler. Dropped if the game hasn't loaded yet. */
	call(name: string, payload: unknown = null): void {
		global.Module?.pandoraInvoke?.(name, JSON.stringify(payload));
	}
};
