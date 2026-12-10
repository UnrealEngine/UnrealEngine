# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

TestPropertyChanged<public> := module:
    # The hook logs into a separate object; a var on the class itself would recurse through its own hook.
    change_log<public> := class:
        var Entries<public>:[]string = array{}

    changed_class<public> := class(property_changed_interface):
        Changes<public>:change_log = change_log{}

        OnPropertyChangedFromVerse<override>(PropertyName:string)<transacts>:void =
            set Changes.Entries += array{PropertyName}

        var I<public>:int = 0
        var Arr<public>:[]int = array{1, 2, 3}
        var Map<public>:[int]int = map{}
        var S<public>:mutable_struct = mutable_struct{}
        var Ss<public>:[]mutable_struct = array{mutable_struct{}}

    # Holds changed_class objects in vars, so a hook wrongly called on the holder shows up in its own Changes.
    changed_holder<public> := class(property_changed_interface):
        Changes<public>:change_log = change_log{}

        OnPropertyChangedFromVerse<override>(PropertyName:string)<transacts>:void =
            set Changes.Entries += array{PropertyName}

        var Inner<public>:changed_class = changed_class{}
        var Objs<public>:[]changed_class = array{changed_class{}, changed_class{}}
        var ObjsObjs<public>:[][]changed_class = array{array{changed_class{}, changed_class{}}}
        var ArrArr<public>:[][]int = array{array{1, 2}, array{3, 4}}
