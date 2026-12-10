# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/Script/ModularTestVerseTests.UVerseTestTaskHelper")
verse_test_task_base<native><epic_internal> := class<abstract>:

verse_test_task_helper<native><epic_internal> := class(verse_test_task_base):

    RunSimpleSuccessTask<native_callable><epic_internal>()<suspends>:logic = true

    RunSimpleFailureTask<native_callable><epic_internal>()<suspends>:logic = false
