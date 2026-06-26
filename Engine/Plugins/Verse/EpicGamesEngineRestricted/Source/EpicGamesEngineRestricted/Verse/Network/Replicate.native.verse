# Copyright Epic Games, Inc. All Rights Reserved.

@attribscope_data @customattribhandler
replicated_attribute<epic_internal> := class<internal><computes>(attribute):
    ReplicationArgs:string

# TODO: Add more structured replication args to control the replication condition and optimal data compression
replicated<epic_internal><constructor>(ReplicationArgs:string)<computes> := replicated_attribute:
    ReplicationArgs := ReplicationArgs

@attribscope_struct
replicatable<epic_internal> := class<internal><computes>(attribute):
