# Copyright Epic Games, Inc. All Rights Reserved.

# Module-level data definitions whose access level is stated in a form of its own. Every fact `semacompare Main` lists of this file is expected to be `same`.

# scoped{} access levels with module paths
ScopedToMain<scoped{/incremental.test/SemaCorpus/Main}>:int = 1
ScopedToInner<scoped{/incremental.test/SemaCorpus/Main/Inner}>:int = 1
ScopedToBoth<scoped{/incremental.test/SemaCorpus/Main, /incremental.test/SemaCorpus/Main/Inner}>:int = 1
ScopedToMainTwice<scoped{/incremental.test/SemaCorpus/Main, /incremental.test/SemaCorpus/Main}>:int = 1
