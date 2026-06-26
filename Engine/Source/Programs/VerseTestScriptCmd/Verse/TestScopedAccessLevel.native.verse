# Copyright Epic Games, Inc. All Rights Reserved.

verse_vm_todo
{
TestScopedAccessLevels<public> := module:
    VerseVerseScope<public> := scoped{/Verse.org/Verse}
    VerseScope<public> := scoped{/Verse.org}

ModuleWithInternals<public> := module:
    InternalEnum<internal> := enum:
        eA
        eB
        eC
}
