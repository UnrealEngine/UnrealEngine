// Copyright Epic Games, Inc. All Rights Reserved.

// The workspaces RoboMerge has merged or submitted in since it started: each edge's client
// (EdgeBot.getWorkspace) and the commit workspaces (acquireCommitWorkspace). Agents' workspaces
// are owned by the same Perforce user, so the user can't tell them apart; the name can.
// A RoboMerge workspace not used since a restart holds only leftovers, which may be unlocked.

const ownWorkspaces = new Set<string>()

export function rememberOwnWorkspace(name: string) {
	ownWorkspaces.add(name.toLowerCase())
}

export function isOwnWorkspace(name: string) {
	return ownWorkspaces.has(name.toLowerCase())
}
