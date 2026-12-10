# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_data @customattribhandler
replicated_attribute<epic_internal> := class<internal><computes>(attribute):
    ReplicationArgs:string

# TODO: Add more structured replication args to control the replication condition and optimal data compression
replicated<epic_internal><constructor>(ReplicationArgs:string)<computes> := replicated_attribute:
    ReplicationArgs := ReplicationArgs

@attribscope_struct
replicatable<epic_internal> := class<internal><computes>(attribute):
