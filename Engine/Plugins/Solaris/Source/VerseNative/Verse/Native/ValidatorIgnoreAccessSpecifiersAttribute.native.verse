# Copyright Epic Games, Inc. All Rights Reserved.

# Marks a native field without `@editable` that generated code, a Verse setter or an editor tool overrides on the author's behalf,
# so an override recorded on it is not an access violation. Only valid on epic_internal or private fields. The attribute handler
# records it as property metadata that only the Verse property validator reads; the editor does not read it. A field with
# `@editable` opts out of access validation with `@editable{EditorIgnoreAccessSpecifiers := true}` instead.
@attribscope_data @customattribhandler
validator_ignore_access_specifiers<epic_internal> := class<computes>(attribute) {}
