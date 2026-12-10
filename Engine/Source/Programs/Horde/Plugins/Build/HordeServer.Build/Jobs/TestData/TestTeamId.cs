// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using EpicGames.Core;
using HordeServer.Utilities;
using MongoDB.Bson;

namespace HordeServer.Jobs.TestData
{
	/// <summary>
	/// Identifier for a registered test team
	/// </summary>
	/// <param name="Id">Id to construct from</param>
	[JsonSchemaString]
	[TypeConverter(typeof(ObjectIdTypeConverter<TestTeamId, TestTeamIdConverter>))]
	[ObjectIdConverter(typeof(TestTeamIdConverter))]
	public record struct TestTeamId(ObjectId Id)
	{
		/// <summary>
		/// Default empty value for test team id
		/// </summary>
		public static TestTeamId Empty { get; } = default;

		/// <summary>
		/// Creates a new <see cref="TestTeamId"/>
		/// </summary>
		public static TestTeamId GenerateNewId() => new TestTeamId(ObjectId.GenerateNewId());

		/// <inheritdoc cref="ObjectId.Parse(System.String)"/>
		public static TestTeamId Parse(string text) => new TestTeamId(ObjectId.Parse(text));

		/// <inheritdoc cref="ObjectId.TryParse(System.String, out ObjectId)"/>
		public static bool TryParse(string text, out TestTeamId id)
		{
			if (ObjectId.TryParse(text, out ObjectId objectId))
			{
				id = new TestTeamId(objectId);
				return true;
			}
			else
			{
				id = default;
				return false;
			}
		}

		/// <inheritdoc/>
		public override string ToString() => Id.ToString();
	}

	/// <summary>
	/// Converter to and from <see cref="ObjectId"/> instances.
	/// </summary>
	class TestTeamIdConverter : ObjectIdConverter<TestTeamId>
	{
		/// <inheritdoc/>
		public override TestTeamId FromObjectId(ObjectId id) => new TestTeamId(id);

		/// <inheritdoc/>
		public override ObjectId ToObjectId(TestTeamId value) => value.Id;
	}
}
