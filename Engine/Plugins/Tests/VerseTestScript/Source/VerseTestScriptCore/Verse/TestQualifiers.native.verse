# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# These definitions need to be exported to the digest with qualifiers in order
# to suppress shadowing errors when compiling the digest.
ModuleWithShadowedDefinitions<public> := module:
    Data<public>:int=0
    Function<public>():int=Data
    e<public> := enum{A,B}
    i<public> := interface{F<public>():int}
    c<public> := class{X<public>:int=0}
    Module<public>:=module{X<public>:int=0}

    ModuleWithShadowingDefinitions<public> := module:
        (ModuleWithShadowingDefinitions:)Data<public>:int = 1
        (ModuleWithShadowingDefinitions:)Function<public>():int=(ModuleWithShadowingDefinitions:)Data
        (ModuleWithShadowingDefinitions:)e<public> := enum{C,D}
        (ModuleWithShadowingDefinitions:)i<public> := interface((ModuleWithShadowedDefinitions:)i){}
        (ModuleWithShadowingDefinitions:)c<public> := class((ModuleWithShadowedDefinitions:)c){X<override>:int=1}
        (ModuleWithShadowingDefinitions:)Module<public>:=module{X<public>:int=1}

TestLocalQualifiersInDigestGeneration<public> := module:
    Foo<public>((local:)A:int, (local:)B:int):void = {}
