# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

<#
Console variable example:

    using { /UnrealEngine.com/Temporary/Diagnostics }

    boost_tuning := class:
        BoostScale<private>:cvar_float = cvar_float{Name := "MyGame.Verse.BoostScale"}

        OnBegin():void=
            # Register once. Registering again later keeps the cvar and its current value.
            if (BoostScale.Register[1.0, "Multiplier on boost strength."]):
                Print("Registered {BoostScale.Name}")

        # Read on events, not every tick: each Get looks the name up.
        GetBoostScale():float = BoostScale.Get[] or 1.0

    # For a one-off read, or a name built at runtime, the ConsoleVariables functions need no object:
    IsBoostEnabled():logic = if (ConsoleVariables.IsCVarEnabled["MyGame.Verse.BoostEnabled"]) then true else false
#>

@doc("A bool console variable, found by its full `Name`. `Get` reads any bool cvar. `Register` creates one named `<Owner>.Verse.<Name>`, such as `MyGame.Verse.BoostEnabled`.")
cvar_logic<native><epic_internal> := class<final>:

    @doc("The full console variable name, such as `MyGame.Verse.BoostEnabled`.")
    Name<native><epic_internal>:string

    @doc("Registers the cvar with normal flags, so the console, ini, -dpcvars and hotfixes can set it, including a value set before this call. Keeps the cvar and its current value when it already exists as a bool. Fails when `Name` is not `<Owner>.Verse.<Name>` or contains whitespace, '=', ',' or '@', or when the cvar exists with another type. A failing transaction never undoes the registration.")
    Register<native><epic_internal>(DefaultValue:logic, Help:string)<decides><transacts>:void

    @doc("Gets the value. Fails when the cvar does not exist, and fails with an error log when it is not a bool.")
    Get<native><epic_internal>()<decides><predicts><reads>:logic

@doc("An int console variable, found by its full `Name`. `Get` reads any int cvar. `Register` creates one named `<Owner>.Verse.<Name>`, such as `MyGame.Verse.BallSpawnType`.")
cvar_int<native><epic_internal> := class<final>:

    @doc("The full console variable name, such as `MyGame.Verse.BallSpawnType`.")
    Name<native><epic_internal>:string

    @doc("Registers the cvar with normal flags, so the console, ini, -dpcvars and hotfixes can set it, including a value set before this call. Keeps the cvar and its current value when it already exists as an int. Fails when `Name` is not `<Owner>.Verse.<Name>` or contains whitespace, '=', ',' or '@', when `DefaultValue` does not fit in 32 bits, or when the cvar exists with another type. A failing transaction never undoes the registration.")
    Register<native><epic_internal>(DefaultValue:int, Help:string)<decides><transacts>:void

    @doc("Gets the value. Fails when the cvar does not exist, and fails with an error log when it is not an int.")
    Get<native><epic_internal>()<decides><predicts><reads>:int

@doc("A float console variable, found by its full `Name`. `Get` reads any float cvar. `Register` creates one named `<Owner>.Verse.<Name>`, such as `MyGame.Verse.BoostScale`.")
cvar_float<native><epic_internal> := class<final>:

    @doc("The full console variable name, such as `MyGame.Verse.BoostScale`.")
    Name<native><epic_internal>:string

    @doc("Registers the cvar with normal flags, so the console, ini, -dpcvars and hotfixes can set it, including a value set before this call. Keeps the cvar and its current value when it already exists as a float. Fails when `Name` is not `<Owner>.Verse.<Name>` or contains whitespace, '=', ',' or '@', when `DefaultValue` is not a finite 32-bit float, or when the cvar exists with another type. A failing transaction never undoes the registration.")
    Register<native><epic_internal>(DefaultValue:float, Help:string)<decides><transacts>:void

    @doc("Gets the value. Fails when the cvar does not exist, and fails with an error log when it is not a float.")
    Get<native><epic_internal>()<decides><predicts><reads>:float

@doc("A string console variable, found by its full `Name`. `Get` reads any string cvar. `Register` creates one named `<Owner>.Verse.<Name>`, such as `MyGame.Verse.ArenaName`.")
cvar_string<native><epic_internal> := class<final>:

    @doc("The full console variable name, such as `MyGame.Verse.ArenaName`.")
    Name<native><epic_internal>:string

    @doc("Registers the cvar with normal flags, so the console, ini, -dpcvars and hotfixes can set it, including a value set before this call. Keeps the cvar and its current value when it already exists as a string. Fails when `Name` is not `<Owner>.Verse.<Name>` or contains whitespace, '=', ',' or '@', or when the cvar exists with another type. A failing transaction never undoes the registration.")
    Register<native><epic_internal>(DefaultValue:string, Help:string)<decides><transacts>:void

    @doc("Gets the value. Fails when the cvar does not exist, and fails with an error log when it is not a string.")
    Get<native><epic_internal>()<decides><predicts><reads>:string

@doc("Reads console variables by name, with no cvar object: for a one-off read or a name built at runtime. A nested module so these names can't clash with the cvar helpers some game modules already define.")
ConsoleVariables<epic_internal> := module:

    @doc("Succeeds when the cvar `Name` exists and is enabled: a true bool, a non-zero int or float, or a string such as \"true\" or \"1\". Fails when it is not enabled or does not exist.")
    IsCVarEnabled<native><epic_internal>(Name:string)<decides><predicts><reads>:void

    @doc("Gets the bool cvar `Name`. Fails when it does not exist, and fails with an error log when it is not a bool.")
    GetCVarAsLogic<native><epic_internal>(Name:string)<decides><predicts><reads>:logic

    @doc("Gets the int cvar `Name`. Fails when it does not exist, and fails with an error log when it is not an int.")
    GetCVarAsInt<native><epic_internal>(Name:string)<decides><predicts><reads>:int

    @doc("Gets the float cvar `Name`. Fails when it does not exist, and fails with an error log when it is not a float.")
    GetCVarAsFloat<native><epic_internal>(Name:string)<decides><predicts><reads>:float

    @doc("Gets the string cvar `Name`. Fails when it does not exist, and fails with an error log when it is not a string.")
    GetCVarAsString<native><epic_internal>(Name:string)<decides><predicts><reads>:string
