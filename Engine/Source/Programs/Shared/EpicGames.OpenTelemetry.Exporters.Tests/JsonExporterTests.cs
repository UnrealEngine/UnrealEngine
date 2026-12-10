// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;
using OpenTelemetry;
using OpenTelemetry.Resources;
using OpenTelemetry.Trace;

namespace EpicGames.OpenTelemetry.Exporters.Tests
{
	[TestClass]
	public class JsonExporterTests
	{
		private DirectoryReference TestDirectory { get; set; } = null!;
		private JsonExporter Exporter { get; set; } = null!;
		private TracerProvider TestTracerProvider { get; set; } = null!;
		private Tracer TestTracer { get; set; } = null!;

		[TestInitialize]
		public void Initialize()
		{
			TestDirectory = DirectoryReference.Combine(new(Path.GetTempPath()), Guid.NewGuid().ToString());
			DirectoryReference.CreateDirectory(TestDirectory);
			Exporter = new(TestDirectory);
			TestTracerProvider = Sdk.CreateTracerProviderBuilder()
				.AddSource("EpicGames.Core.Tests.JsonExporterTests")
				.ConfigureResource(resource =>
					resource.AddService(
						serviceName: "EpicGames.Core.Tests.JsonExporterTests",
						serviceVersion: "1.0.0"))
#pragma warning disable CA2000 // Tracer provider manages lifetimes
				.AddProcessor(new SimpleActivityExportProcessor(Exporter))
#pragma warning restore CA2000
				.Build();
			TestTracer = TestTracerProvider.GetTracer("EpicGames.Core.Tests.JsonExporterTests");
		}

		[TestCleanup]
		public void Cleanup()
		{
			TestTracerProvider.Dispose();
			DirectoryReference.Delete(TestDirectory, recursive: true);
		}

		[TestMethod]
		public void SerializeToJson()
		{
			using (TestTracer.StartActiveSpan("bogusOp1").SetAttribute("age", 94).SetAttribute("foo", "bar"))
			{
			}
			using (TestTracer.StartActiveSpan("bogusOp2").SetAttribute("Service", "myService").SetAttribute("Resource", "myResource"))
			{
			}
			using (TestTracer.StartActiveSpan("bogusOp3").SetAttribute("service", "lowerService").SetAttribute("resource", "lowerResource"))
			{
			}

			TestTracerProvider.ForceFlush();

			FileReference jsonReference = DirectoryReference.EnumerateFiles(TestDirectory, "*.json").Single();
			string json = FileReference.ReadAllText(jsonReference);

			using (JsonDocument document = JsonDocument.Parse(json))
			{
				JsonElement root = document.RootElement;
				JsonElement spansElement = root.GetProperty("Spans");
				List<JsonElement> spansList = [.. spansElement.EnumerateArray()];
				Console.WriteLine(spansList[0]);
				Assert.AreEqual("bogusOp1", spansList[0].GetProperty("Name").GetString());
				Assert.IsNotNull(spansList[0].GetProperty("StartTime").GetDateTime());
				Assert.IsNotNull(spansList[0].GetProperty("FinishTime").GetDateTime());
				Assert.AreEqual("myService", spansList[1].GetProperty("Service").GetString());
				Assert.AreEqual("myResource", spansList[1].GetProperty("Resource").GetString());
				Assert.AreEqual("lowerService", spansList[2].GetProperty("Service").GetString());
				Assert.AreEqual("lowerResource", spansList[2].GetProperty("Resource").GetString());

				JsonElement metadata = spansList[0].GetProperty("Metadata");
				Assert.AreEqual("94", metadata.GetProperty("age").GetString());
				Assert.AreEqual("bar", metadata.GetProperty("foo").GetString());
				Assert.IsFalse(spansList[1].TryGetProperty("Metadata", out _));
			}
		}

		[TestMethod]
		public void ParentIdNamesExportedParent()
		{
			using (TestTracer.StartActiveSpan("parent"))
			{
				using (TestTracer.StartActiveSpan("child"))
				{
				}

				// The parent is still running, so this file holds the child without it.
				TestTracerProvider.ForceFlush();
				using (JsonDocument document = ReadExportedSpans())
				{
					JsonElement child = document.RootElement.GetProperty("Spans").EnumerateArray().Single();
					Assert.IsFalse(child.TryGetProperty("ParentId", out _));
				}
			}

			TestTracerProvider.ForceFlush();
			using (JsonDocument document = ReadExportedSpans())
			{
				List<JsonElement> spansList = [.. document.RootElement.GetProperty("Spans").EnumerateArray()];
				Assert.AreEqual("child", spansList[0].GetProperty("Name").GetString());
				Assert.AreEqual("parent", spansList[1].GetProperty("Name").GetString());
				Assert.AreEqual(spansList[1].GetProperty("SpanId").GetString(), spansList[0].GetProperty("ParentId").GetString());
				Assert.IsFalse(spansList[1].TryGetProperty("ParentId", out _));
			}
		}

		private JsonDocument ReadExportedSpans()
		{
			FileReference jsonReference = DirectoryReference.EnumerateFiles(TestDirectory, "*.json").Single();
			return JsonDocument.Parse(FileReference.ReadAllText(jsonReference));
		}
	}
}
