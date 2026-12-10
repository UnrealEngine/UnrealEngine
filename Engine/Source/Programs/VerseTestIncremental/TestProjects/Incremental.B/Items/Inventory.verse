# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Arrays, maps, options, failable functions, loops and mutable state.

inventory<public> := class:
    var Entries<public>:[]item = array{}
    var Counts<public>:[string]int = map{}
    var Selected<public>:?item = false

    Add<public>(NewItem:item)<transacts>:void =
        set Entries += array{NewItem}
        Previous := Counts[NewItem.Name] or 0
        if (set Counts[NewItem.Name] = Previous + 1) {}

    Find<public>(Name:string)<decides><transacts>:item =
        var Found:?item = false
        for (Candidate : Entries, Candidate.Name = Name):
            set Found = option{Candidate}
        Found?

    TotalValue<public>()<transacts>:int =
        var Sum:int = 0
        for (Entry : Entries):
            set Sum += Entry.Value()
        Sum

    Select<public>(Index:int)<transacts>:void =
        if (Chosen := Entries[Index]):
            set Selected = option{Chosen}
