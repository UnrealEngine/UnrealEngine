# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

# Struct and interface refs both come through Identifier_Class in the AST, so
# the visitor (VerseExportMetadataInjection.cpp) covers all five scopes via
# three cases: Identifier_Class, Identifier_Data, Identifier_Function.
@attribscope_class @attribscope_struct @attribscope_data @attribscope_function @attribscope_interface
export_metadata<epic_internal> := class<computes>(attribute):
    Category<epic_internal>:string
    Key<epic_internal>:string
    Value<epic_internal>:string
