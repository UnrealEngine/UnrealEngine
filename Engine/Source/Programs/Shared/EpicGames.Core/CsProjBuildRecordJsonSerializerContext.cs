// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
