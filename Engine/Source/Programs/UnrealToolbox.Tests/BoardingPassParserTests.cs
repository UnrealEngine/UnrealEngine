// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers <see cref="BoardingPassParser"/> ingest of the <c>builtbytes</c> field into
	/// <see cref="CatalogEntry.Detail"/> as a <see cref="BoardingPassDetail"/> — the data the catalog
	/// list-detail disk view consumes without a package resolve.
	/// </summary>
	public class BoardingPassParserTests
	{
		[Fact]
		public void Parameter_definitions_are_exposed_without_changing_the_ticket()
		{
			BoardingPass package = Assert.IsType<BoardingPass>(new BoardingPassParser().TryParsePackage("id", BoardingPassParametersTests.Ticket));
			Assert.Equal(5, package.Parameters.Definitions.Count);
			Assert.Equal(BoardingPassParametersTests.Ticket, package.RawJson);
		}

		[Fact]
		public void Invalid_parameters_do_not_enter_catalog_and_explain_the_resolution_failure()
		{
			const string json = """{"version":"v0.02","parameters":{"--secret":{"type":"password","label":"Secret","default":"synthetic-secret"}}}""";
			BoardingPassParser parser = new BoardingPassParser();
			Assert.Null(parser.TryParseEntry("id", Ref, json));
			PackageResolutionException error = Assert.Throws<PackageResolutionException>(() => parser.TryParsePackage("id", json));
			Assert.Contains("--secret", error.Message);
			Assert.Contains("Password parameters are not supported", error.Message);
			Assert.DoesNotContain("synthetic-secret", error.ToString());
		}

		static readonly PackageRef Ref = new PackageRef("file", "x.json");

		static string Json(string? builtBytesLiteral) =>
			builtBytesLiteral is null
				? "{\"version\":\"v0.02\",\"description\":\"d\",\"stream\":\"//Project/Main\"}"
				: $"{{\"version\":\"v0.02\",\"description\":\"d\",\"stream\":\"//Project/Main\",\"builtbytes\":{builtBytesLiteral}}}";

		[Fact]
		public void Parses_builtbytes_into_detail()
		{
			CatalogEntry? entry = new BoardingPassParser().TryParseEntry("id", Ref, Json("1030792151040"));

			BoardingPassDetail detail = Assert.IsType<BoardingPassDetail>(entry!.Detail);
			Assert.Equal(1030792151040L, detail.BuiltBytes);
		}

		[Fact]
		public void Missing_builtbytes_yields_null_estimate()
		{
			CatalogEntry? entry = new BoardingPassParser().TryParseEntry("id", Ref, Json(null));

			BoardingPassDetail detail = Assert.IsType<BoardingPassDetail>(entry!.Detail);
			Assert.Null(detail.BuiltBytes);
		}

		[Fact]
		public void Non_numeric_builtbytes_yields_null_estimate()
		{
			CatalogEntry? entry = new BoardingPassParser().TryParseEntry("id", Ref, Json("\"not-a-number\""));

			BoardingPassDetail detail = Assert.IsType<BoardingPassDetail>(entry!.Detail);
			Assert.Null(detail.BuiltBytes);
		}

		[Fact]
		public void Non_v002_payload_is_not_parsed()
		{
			CatalogEntry? entry = new BoardingPassParser().TryParseEntry("id", Ref, "{\"version\":\"v0.01\"}");

			Assert.Null(entry);
		}

		[Theory]
		[InlineData("{\"version\":42}")]
		[InlineData("{\"version\":\"v0.02\",\"description\":42}")]
		[InlineData("{\"version\":\"v0.02\",\"stream\":42}")]
		public void Wrong_typed_string_fields_are_not_parsed(string json)
		{
			BoardingPassParser parser = new BoardingPassParser();

			Assert.Null(parser.TryParseEntry("id", Ref, json));
			Assert.Null(parser.TryParsePackage("id", json));
		}

		[Fact]
		public void Package_label_is_the_description_field()
		{
			// The user-facing label is the pass's own description field, parsed from the source (never derived from the id).
			TravelPackage? package = new BoardingPassParser().TryParsePackage("id", Json(null));

			Assert.Equal("d", package!.Label);
		}

		[Fact]
		public void Package_label_is_null_when_the_description_is_absent()
		{
			TravelPackage? package = new BoardingPassParser().TryParsePackage("id", "{\"version\":\"v0.02\",\"stream\":\"//Project/Main\"}");

			// No description in the source -> null label (a display falls back to the identifier), never fabricated.
			Assert.NotNull(package);
			Assert.Null(package!.Label);
		}
	}
}
