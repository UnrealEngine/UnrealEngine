// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The one translation unit that defines the compiled catalogues: AnimationValidation.Build.cs generates
// AnimationValidationCatalogues.inl from Docs/Catalogue/*.catalogue.json at build time (the rule constants, each
// catalogue's data and GetCatalogues), so the catalogue files are the single source and this file never changes
#include "AnimationValidationCatalogues.inl"
