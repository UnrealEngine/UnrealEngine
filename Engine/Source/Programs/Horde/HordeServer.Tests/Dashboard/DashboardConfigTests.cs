// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using HordeServer.Configuration;
using HordeServer.Dashboard;
using HordeServer.Server;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace HordeServer.Tests.Dashboard
{
	[TestClass]
	public class DashboardConfigTests
	{
		readonly JsonSerializerOptions _jsonOptions = new JsonSerializerOptions { DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingDefault };

		// 8-byte PNG signature followed by a distinguishing byte
		static byte[] MakeImage(byte marker)
			=> new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, marker };

		[TestMethod]
		public async Task HolidayImagesLoadAsResourcesAsync()
		{
			InMemoryConfigSource source = new InMemoryConfigSource();

			byte[] logoData = MakeImage(1);
			byte[] headerData = MakeImage(2);
			Uri logoUri = new Uri("memory:///holidays/logo.png");
			Uri headerUri = new Uri("memory:///holidays/header.png");
			source.Add(logoUri, logoData);
			source.Add(headerUri, headerData);

			Uri configUri = new Uri("memory:///dashboard.json");
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(new DashboardHolidayConfig
			{
				Id = "winter",
				Name = "Winter",
				Start = "12-20",
				End = "01-02",
				Logo = new ConfigResource { Path = logoUri.ToString() },
				HeaderImage = new ConfigResource { Path = headerUri.ToString() },
			});
			source.Add(configUri, JsonSerializer.SerializeToUtf8Bytes(config, _jsonOptions));

			Dictionary<string, IConfigSource> sources = new Dictionary<string, IConfigSource>();
			sources["memory"] = source;
			ConfigContext context = new ConfigContext(_jsonOptions, sources, NullLogger.Instance);

			DashboardConfig result = await context.ReadAsync<DashboardConfig>(configUri, CancellationToken.None);

			Assert.AreEqual(1, result.Holidays.Count);
			DashboardHolidayConfig holiday = result.Holidays[0];
			Assert.AreEqual("winter", holiday.Id);
			CollectionAssert.AreEqual(logoData, holiday.Logo!.Data.ToArray());
			CollectionAssert.AreEqual(headerData, holiday.HeaderImage!.Data.ToArray());
			Assert.IsNull(holiday.LogoDarkTheme);
		}

		[TestMethod]
		public async Task IncludedHolidaysPrecedeIncludingFilesOwnAsync()
		{
			InMemoryConfigSource source = new InMemoryConfigSource();

			// Written as explicit JSON: serialising a DashboardConfig also writes its scalar defaults into
			// both files, and the loader rejects a scalar property defined in two files.
			Uri baseUri = new Uri("memory:///base.dashboard.json");
			source.Add(baseUri, System.Text.Encoding.UTF8.GetBytes(
				"{ \"Holidays\": [ { \"Id\": \"from-include\", \"Name\": \"From Include\", \"Start\": \"12-20\", \"End\": \"01-02\" } ] }"));

			Uri configUri = new Uri("memory:///dashboard.json");
			source.Add(configUri, System.Text.Encoding.UTF8.GetBytes(
				$"{{ \"Include\": [ {{ \"Path\": \"{baseUri}\" }} ], \"Holidays\": [ {{ \"Id\": \"own\", \"Name\": \"Own\", \"Start\": \"12-20\", \"End\": \"01-02\" }} ] }}"));

			Dictionary<string, IConfigSource> sources = new Dictionary<string, IConfigSource>();
			sources["memory"] = source;
			ConfigContext context = new ConfigContext(_jsonOptions, sources, NullLogger.Instance);

			DashboardConfig result = await context.ReadAsync<DashboardConfig>(configUri, CancellationToken.None);

			CollectionAssert.AreEqual(new[] { "from-include", "own" }, result.Holidays.ConvertAll(x => x.Id));
		}

		static ConfigResource MakeResource(byte marker)
			=> new ConfigResource { Data = MakeImage(marker) };

		static DashboardHolidayConfig MakeHoliday(string id, ConfigResource? logo, ConfigResource? headerImage = null, ConfigResource? logoDarkTheme = null)
			=> new DashboardHolidayConfig { Id = id, Name = id, Start = "12-20", End = "01-02", Logo = logo, HeaderImage = headerImage, LogoDarkTheme = logoDarkTheme };

		[TestMethod]
		public void PostLoadRejectsDuplicateHolidayIds()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeHoliday("winter", MakeResource(1)));
			config.Holidays.Add(MakeHoliday("WINTER", MakeResource(2)));

			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
			StringAssert.Contains(ex.Message, "WINTER", StringComparison.Ordinal);
		}

		[TestMethod]
		public void PostLoadRejectsEmptyHolidayId()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeHoliday("winter", MakeResource(1)));
			config.Holidays.Add(MakeHoliday("", MakeResource(2)));

			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
			StringAssert.Contains(ex.Message, "index 1", StringComparison.Ordinal);
		}

		[TestMethod]
		public void PostLoadRejectsHolidayIdWithReservedCharacters()
		{
			foreach (string id in new[] { "a/b", "a b", "a%2Fb", "a?b", "a#b", "a\\b", "a\n" })
			{
				DashboardConfig config = new DashboardConfig();
				config.Holidays.Add(MakeHoliday(id, MakeResource(1)));

				InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
				StringAssert.Contains(ex.Message, id, StringComparison.Ordinal);
				StringAssert.Contains(ex.Message, "index 0", StringComparison.Ordinal);
			}

			DashboardConfig valid = new DashboardConfig();
			valid.Holidays.Add(MakeHoliday("winter_2026.1", MakeResource(1)));
			valid.Holidays.Add(MakeHoliday("spring-fest", MakeResource(2)));
			valid.PostLoad();
		}

		[TestMethod]
		public void PostLoadRejectsHolidayIdsThatDoNotStartWithLetterOrDigit()
		{
			// '.' and '..' are removed by URL dot-segment normalisation, so the image routes would never match
			foreach (string id in new[] { ".", "..", ".hidden", "-x", "_x" })
			{
				DashboardConfig config = new DashboardConfig();
				config.Holidays.Add(MakeHoliday(id, MakeResource(1)));

				InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
				StringAssert.Contains(ex.Message, $"'{id}'", StringComparison.Ordinal);
				StringAssert.Contains(ex.Message, "index 0", StringComparison.Ordinal);
			}

			DashboardConfig valid = new DashboardConfig();
			foreach (string id in new[] { "a", "a.b", "winter_2026.1", "spring-fest", "2026-fest" })
			{
				valid.Holidays.Add(MakeHoliday(id, MakeResource(1)));
			}
			valid.PostLoad();
		}

		[TestMethod]
		public void PostLoadRejectsHolidayWithoutImages()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeHoliday("winter", null));

			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
			StringAssert.Contains(ex.Message, "winter", StringComparison.Ordinal);
		}

		[TestMethod]
		public void PostLoadRejectsDarkThemeLogoWithoutLogo()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeHoliday("winter", null, MakeResource(1), MakeResource(2)));

			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
			StringAssert.Contains(ex.Message, "winter", StringComparison.Ordinal);
		}

		[TestMethod]
		public void GlobalConfigPostLoadValidatesHolidays()
		{
			GlobalConfig gc = new GlobalConfig();
			gc.Dashboard.Holidays.Add(MakeHoliday("winter", null));

			Assert.ThrowsExactly<InvalidOperationException>(() => gc.PostLoad(new ServerSettings(), [], []));
		}

		static DashboardHolidayConfig MakeWindow(string id, string start, string end)
			=> new DashboardHolidayConfig { Id = id, Name = id, Start = start, End = end, Logo = MakeResource(1) };

		[TestMethod]
		public void PostLoadAcceptsOneOffWindow()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeWindow("launch", "2026-03-01", "2026-03-01"));
			// Accepted if PostLoad does not throw
			config.PostLoad();
		}

		[TestMethod]
		public void PostLoadAcceptsRecurringWindowAcrossNewYear()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeWindow("winter", "12-20", "01-02"));
			config.Holidays.Add(MakeWindow("leap", "02-29", "02-29"));
			// Accepted if PostLoad does not throw
			config.PostLoad();
		}

		[TestMethod]
		public void PostLoadRejectsMixedWindowForms()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeWindow("mixed", "2026-12-20", "01-02"));

			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
			StringAssert.Contains(ex.Message, "mixed", StringComparison.Ordinal);
		}

		[TestMethod]
		public void PostLoadRejectsInvalidCalendarDate()
		{
			DashboardConfig oneOff = new DashboardConfig();
			oneOff.Holidays.Add(MakeWindow("bad-date", "2026-02-30", "2026-03-01"));
			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => oneOff.PostLoad());
			StringAssert.Contains(ex.Message, "bad-date", StringComparison.Ordinal);

			DashboardConfig recurring = new DashboardConfig();
			recurring.Holidays.Add(MakeWindow("bad-month", "13-01", "01-02"));
			ex = Assert.ThrowsExactly<InvalidOperationException>(() => recurring.PostLoad());
			StringAssert.Contains(ex.Message, "bad-month", StringComparison.Ordinal);
		}

		[TestMethod]
		public void PostLoadRejectsMonthDayWithTrailingNewline()
		{
			// A regex '$' matches before a trailing newline, but the dashboard's pattern rejects it
			foreach ((string start, string end) in new[] { ("12-20\n", "01-02"), ("12-20", "01-02\n") })
			{
				DashboardConfig config = new DashboardConfig();
				config.Holidays.Add(MakeWindow("nl", start, end));

				InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
				StringAssert.Contains(ex.Message, "nl", StringComparison.Ordinal);
			}

			// The same window without the newline still loads
			DashboardConfig valid = new DashboardConfig();
			valid.Holidays.Add(MakeWindow("nl", "12-20", "01-02"));
			valid.PostLoad();
		}

		[TestMethod]
		public void PostLoadRejectsEmptyHolidayName()
		{
			// An explicit JSON null leaves Name null despite the non-nullable declaration
			foreach (string? name in new[] { "", "   ", null })
			{
				DashboardConfig config = new DashboardConfig();
				DashboardHolidayConfig holiday = MakeWindow("unnamed", "12-20", "01-02");
				holiday.Name = name!;
				config.Holidays.Add(holiday);

				InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
				StringAssert.Contains(ex.Message, "unnamed", StringComparison.Ordinal);
				StringAssert.Contains(ex.Message, "index 0", StringComparison.Ordinal);
			}
		}

		[TestMethod]
		public void PostLoadAcceptsHolidayNameWithSurroundingSpaces()
		{
			DashboardConfig config = new DashboardConfig();
			DashboardHolidayConfig holiday = MakeWindow("fest", "12-20", "01-02");
			holiday.Name = "  Fest  ";
			config.Holidays.Add(holiday);
			// Accepted if PostLoad does not throw
			config.PostLoad();
		}

		[TestMethod]
		public void PostLoadRejectsOneOffEndBeforeStart()
		{
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeWindow("backwards", "2026-03-02", "2026-03-01"));

			InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
			StringAssert.Contains(ex.Message, "backwards", StringComparison.Ordinal);
		}

		[TestMethod]
		public void PostLoadNamesHolidayWhenStartIsNull()
		{
			// An explicit JSON null leaves the property null despite the non-nullable declaration
			foreach (string? end in new[] { "01-02", "2026-03-01", null })
			{
				DashboardConfig config = new DashboardConfig();
				config.Holidays.Add(MakeWindow("null-start", null!, end!));

				InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
				StringAssert.Contains(ex.Message, "null-start", StringComparison.Ordinal);
			}
		}

		[TestMethod]
		public void PostLoadNamesHolidayWhenEndIsNull()
		{
			foreach (string start in new[] { "12-20", "2026-03-01" })
			{
				DashboardConfig config = new DashboardConfig();
				config.Holidays.Add(MakeWindow("null-end", start, null!));

				InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
				StringAssert.Contains(ex.Message, "null-end", StringComparison.Ordinal);
			}
		}

		static ConfigResource MakePathResource(string path)
			=> new ConfigResource { Path = path, Data = MakeImage(1) };

		static DashboardConfig MakeConfigWithImage(string field, string path)
		{
			ConfigResource resource = MakePathResource(path);
			DashboardHolidayConfig holiday = field switch
			{
				"Logo" => MakeHoliday("winter", resource),
				"LogoDarkTheme" => MakeHoliday("winter", MakePathResource("memory:///ok.png"), null, resource),
				_ => MakeHoliday("winter", null, resource)
			};
			DashboardConfig config = new DashboardConfig();
			config.Holidays.Add(MakeHoliday("first", MakeResource(1)));
			config.Holidays.Add(holiday);
			return config;
		}

		[TestMethod]
		public void PostLoadRejectsNonImageHolidayResource()
		{
			foreach (string field in new[] { "Logo", "LogoDarkTheme", "HeaderImage" })
			{
				foreach (string path in new[] { "memory:///x.html", "memory:///x.exe", "memory:///noextension", "memory:///x.png.html", "memory:///x." })
				{
					DashboardConfig config = MakeConfigWithImage(field, path);

					InvalidOperationException ex = Assert.ThrowsExactly<InvalidOperationException>(() => config.PostLoad());
					StringAssert.Contains(ex.Message, "index 1", StringComparison.Ordinal);
					StringAssert.Contains(ex.Message, "winter", StringComparison.Ordinal);
					StringAssert.Contains(ex.Message, field, StringComparison.Ordinal);
					StringAssert.Contains(ex.Message, path, StringComparison.Ordinal);
				}
			}
		}

		[TestMethod]
		public void PostLoadAcceptsAllowedHolidayImageExtensions()
		{
			foreach (string ext in new[] { "png", "jpg", "jpeg", "gif", "webp", "svg", "PNG", "Svg" })
			{
				foreach (string field in new[] { "Logo", "LogoDarkTheme", "HeaderImage" })
				{
					MakeConfigWithImage(field, $"memory:///x.{ext}").PostLoad();
				}
			}
		}

		[TestMethod]
		public void PostLoadAcceptsEmptyHolidays()
		{
			new DashboardConfig().PostLoad();
			new GlobalConfig().PostLoad(new ServerSettings(), [], []);
		}
	}
}
