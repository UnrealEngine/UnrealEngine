# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@import_as("/Script/VerseSimulation.UVerseTeam")
team_base<native> := class<abstract>:

team<native><public> := class<unique><epic_internal>(team_base){}
