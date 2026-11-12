# Copyright Epic Games, Inc. All Rights Reserved.

TestScopedAccessLevels<public> := module:
    VerseVerseScope<public> := scoped{/Verse.org/Verse}
    VerseScope<public> := scoped{/Verse.org}

ModuleWithInternals<public> := module:
    InternalEnum<internal> := enum:
        eA
        eB
        eC
