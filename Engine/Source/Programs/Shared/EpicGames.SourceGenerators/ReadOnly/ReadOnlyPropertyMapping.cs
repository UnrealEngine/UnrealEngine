// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;
using Microsoft.CodeAnalysis;

namespace EpicGames.SourceGenerators.ReadOnly;

/// <summary>
/// The result of mapping a wrapped property's type to its read-only form.
/// </summary>
internal record ReadOnlyPropertyMapping(
	string ReadOnlyType,
	string TransformFormat,
	bool NeedsExplicitImpl,
	ImmutableArray<ITypeSymbol> ExposedTypes,
	bool IsWrappedSubObject);
