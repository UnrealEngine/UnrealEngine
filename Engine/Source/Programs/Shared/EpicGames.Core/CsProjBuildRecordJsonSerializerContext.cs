// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json.Serialization;

namespace EpicGames.Core;

/// <summary>
/// Source-generated serialization metadata for build records, so reading and writing them needs no reflection. Public
/// because the records are read and written outside this assembly.
/// </summary>
[JsonSerializable(typeof(CsProjBuildRecord))]
public partial class CsProjBuildRecordJsonSerializerContext : JsonSerializerContext
{
}
