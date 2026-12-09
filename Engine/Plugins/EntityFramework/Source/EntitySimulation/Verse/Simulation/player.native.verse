# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@hide_in_editor
player<native><public> := class<unique><epic_internal><persistent><module_scoped_var_weak_map_key>(agent):
    @doc("{
    }Succeeds when this `player` may be used as a module-scoped `var` `weak_map` key. {
    }This coincides with the corresponding player having joined the game and not yet {
    }left. Using a `player` as a module-scope `var` `weak_map` key when this method {
    }fails results in a runtime error.")
    IsActive<native><public>()<reads><decides>:void
