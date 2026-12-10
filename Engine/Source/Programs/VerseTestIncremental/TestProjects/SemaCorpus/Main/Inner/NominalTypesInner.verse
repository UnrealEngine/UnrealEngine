# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A class, enum and type alias of the module one up as a value domain, and those of this module. Every fact `semacompare Main` lists of this file is expected to be `same`.

inner_class := class{}
inner_enum := enum{Only}
inner_alias := ?inner_class
inner_alias_outer := []nominal_class

InnerUsesOuterClass:?nominal_class = false
InnerUsesOuterEnum:nominal_enum = nominal_enum.First
InnerUsesOuterAlias:alias_class_option = false
InnerUsesInnerClass:?inner_class = false
InnerUsesInnerEnum:inner_enum = inner_enum.Only
InnerUsesInnerAlias:inner_alias = false
InnerUsesInnerAliasOuter:inner_alias_outer = array{}
