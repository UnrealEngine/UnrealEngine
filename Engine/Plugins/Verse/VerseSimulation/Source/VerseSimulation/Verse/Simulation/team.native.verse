# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/Script/VerseSimulation.UVerseTeam")
team_base<native> := class<abstract>:

team<native><public> := class<unique><epic_internal>(team_base){}
