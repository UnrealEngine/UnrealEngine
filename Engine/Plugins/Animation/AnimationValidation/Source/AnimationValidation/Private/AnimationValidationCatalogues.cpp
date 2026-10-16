// Copyright Epic Games, Inc. All Rights Reserved.

// The one translation unit that defines the compiled catalogues: AnimationValidation.Build.cs generates
// AnimationValidationCatalogues.inl from Docs/Catalogue/*.catalogue.json at build time (the rule constants, each
// catalogue's data and GetCatalogues), so the catalogue files are the single source and this file never changes
#include "AnimationValidationCatalogues.inl"
