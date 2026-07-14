// Copyright Epic Games, Inc. All Rights Reserved.

// Whether the user-facing backout facility is permitted for a given stream.
// Backout can be disabled bot-wide (BotConfig.enableBackout) or per-node
// (NodeOptions.enableBackout); the bot flag wins. Shared by the backout
// verify/execute gate (ipc.ts) and the trackchange menu (so the menu item can
// be greyed out with the reason). Default is enabled -- only an explicit
// `false` disables.

import { GraphBot } from './graphbot'

// Returns a human-readable reason if backout is disabled for the stream, or
// null if it is allowed (including when no matching node is found).
export function backoutDisabledReason(graphBots: Iterable<GraphBot>, stream: string): string | null {
	const target = stream.toLowerCase()
	for (const graphBot of graphBots) {
		const graph = graphBot.branchGraph
		for (const branch of graph.branches) {
			if (branch.stream && branch.stream.toLowerCase() === target) {
				if (graph.config.enableBackout === false) {
					return `Backout is disabled for the ${graph.botname} bot.`
				}
				if (branch.config.enableBackout === false) {
					return `Backout is disabled for ${branch.name}.`
				}
				return null
			}
		}
	}
	return null
}
