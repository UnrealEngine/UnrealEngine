// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="V002BoardingPassParser"/> ingest of the <c>builtbytes</c> field into
	/// <see cref="CatalogEntry.Detail"/> as a <see cref="BoardingPassDetail"/> — the data the catalog
	/// list-detail disk view consumes without a package resolve.
	/// </summary>
	public class V002BoardingPassParserTests
	{
		static readonly PackageRef Ref = new PackageRef("file", "x.json");

		static string Json(string? builtBytesLiteral) =>
			builtBytesLiteral is null
				? "{\"version\":\"v0.02\",\"description\":\"d\",\"stream\":\"//Fortnite/Main\"}"
				: $"{{\"version\":\"v0.02\",\"description\":\"d\",\"stream\":\"//Fortnite/Main\",\"builtbytes\":{builtBytesLiteral}}}";

		[Fact]
		public void Parses_builtbytes_into_detail()
		{
			CatalogEntry? entry = new V002BoardingPassParser().TryParseEntry("id", Ref, Json("1030792151040"));

			BoardingPassDetail detail = Assert.IsType<BoardingPassDetail>(entry!.Detail);
			Assert.Equal(1030792151040L, detail.BuiltBytes);
		}

		[Fact]
		public void Missing_builtbytes_yields_null_estimate()
		{
			CatalogEntry? entry = new V002BoardingPassParser().TryParseEntry("id", Ref, Json(null));

			BoardingPassDetail detail = Assert.IsType<BoardingPassDetail>(entry!.Detail);
			Assert.Null(detail.BuiltBytes);
		}

		[Fact]
		public void Non_numeric_builtbytes_yields_null_estimate()
		{
			CatalogEntry? entry = new V002BoardingPassParser().TryParseEntry("id", Ref, Json("\"not-a-number\""));

			BoardingPassDetail detail = Assert.IsType<BoardingPassDetail>(entry!.Detail);
			Assert.Null(detail.BuiltBytes);
		}

		[Fact]
		public void Non_v002_payload_is_not_parsed()
		{
			CatalogEntry? entry = new V002BoardingPassParser().TryParseEntry("id", Ref, "{\"version\":\"v0.01\"}");

			Assert.Null(entry);
		}

		[Theory]
		[InlineData("{\"version\":42}")]
		[InlineData("{\"version\":\"v0.02\",\"description\":42}")]
		[InlineData("{\"version\":\"v0.02\",\"stream\":42}")]
		public void Wrong_typed_string_fields_are_not_parsed(string json)
		{
			V002BoardingPassParser parser = new V002BoardingPassParser();

			Assert.Null(parser.TryParseEntry("id", Ref, json));
			Assert.Null(parser.TryParsePackage("id", json));
		}

		[Fact]
		public void Package_label_is_the_description_field()
		{
			// The user-facing label is the pass's own description field, parsed from the source (never derived from the id).
			TravelPackage? package = new V002BoardingPassParser().TryParsePackage("id", Json(null));

			Assert.Equal("d", package!.Label);
		}

		[Fact]
		public void Package_label_is_null_when_the_description_is_absent()
		{
			TravelPackage? package = new V002BoardingPassParser().TryParsePackage("id", "{\"version\":\"v0.02\",\"stream\":\"//Fortnite/Main\"}");

			// No description in the source -> null label (a display falls back to the identifier), never fabricated.
			Assert.NotNull(package);
			Assert.Null(package!.Label);
		}
	}
}
