# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.Egreeting_style")
greeting_style<native> := enum:
    Friendly,
    Hostile

greeting_style_vni<native> := enum:
    Friendly,
    Hostile

# Test named parameters to `native` and `native_callable` functions
NativeNamed := module:
    Greeting<native>(?Name:string, ?Punctuation:string = "!"):string

    Test<native_callable>(?Name:string, ?Punctuation:string = "!"):string =
        Greeting(?Name := Name, ?Punctuation := Punctuation)

    GreetingAsync<native>(Name:string, ?Punctuation:string = "!", ?Style:greeting_style = greeting_style.Friendly)<suspends>:string

    TestAsync<native_callable>()<suspends>:string =
        GreetingAsync("world") + " " + GreetingAsync("world", ?Punctuation := "!!", ?Style := greeting_style.Hostile)

    @import_as("/*.UVNativeNamedLogger")
    logger<native> := class:
        DefaultDuration<native><public>:float = 1.0
        (logger:)Print<native><public>(Message:string, ?Duration:float = DefaultDuration)<computes>:string

    LoggerTest<native_callable>(Message:string):string =
        Logger := logger{}
        Logger.Print(Message)

# Test named parameters to `native` and `native_callable` functions
NativeNamed_vni := module:
    Greeting<native>(?Name:string, ?Punctuation:string = "!"):string

    Test<native_callable>(?Name:string, ?Punctuation:string = "!"):string =
        Greeting(?Name := Name, ?Punctuation := Punctuation)

    GreetingAsync<native>(Name:string, ?Punctuation:string = "!", ?Style:greeting_style_vni = greeting_style_vni.Friendly)<suspends>:string

    TestAsync<native_callable>()<suspends>:string =
        GreetingAsync("world") + " " + GreetingAsync("world", ?Punctuation := "!!", ?Style := greeting_style_vni.Hostile)

    logger_vni<native> := class:
        DefaultDuration<native><public>:float = 1.0
        (logger_vni:)Print<native><public>(Message:string, ?Duration:float = DefaultDuration)<computes>:string

    LoggerTest<native_callable>(Message:string):string =
        Logger := logger_vni{}
        Logger.Print(Message)

native_named<native> := class:
    Test<native_callable>(?Name:string, ?Punctuation:string = "!"):string =
        "hello, " + Name + Punctuation
