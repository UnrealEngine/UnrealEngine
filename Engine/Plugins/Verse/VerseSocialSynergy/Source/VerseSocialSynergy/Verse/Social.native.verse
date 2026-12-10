# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/AgentGroup }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

# Identity Semantics:
# - Calling `GetLocalParty()` on two players in the same party returns the SAME instance.
# - This enables identity comparison: `PlayerA.GetLocalParty() = PlayerB.GetLocalParty()` succeeds
#   if and only if they are in the same party.
# - Event subscriptions on a party instance will fire for all members' actions,
#   regardless of which member's `GetLocalParty()` call was used to obtain it.

@available{MinUploadedAtFNVersion := 4210}
@doc("Per-member info for party members. Can be extended with additional fields in future versions.")
party_member_info<native><public> := class<epic_internal>(member_info_interface):

@available{MinUploadedAtFNVersion := 4210}
@doc("Returns the party context for `InPlayer`.\n{
    }Filters by the simulation_entity owning this player.\n{
    }A player is always in a party of at least 1 (themselves).")
(InPlayer:player).GetLocalParty<native><public>()<reads>:agent_group_interface(party_member_info)

# Internal native class that implements `agent_group_interface(party_member_info)`.
# Inherits `/Verse.org/AgentGroup/agent_group` and `/UnrealEngine.com/Social/party_member_info`, which are gated at `40.00` and `42.10`.
@available{MinUploadedAtFNVersion := 4210}
agent_group_party<internal><native> := class<epic_internal>(agent_group(party_member_info)):
