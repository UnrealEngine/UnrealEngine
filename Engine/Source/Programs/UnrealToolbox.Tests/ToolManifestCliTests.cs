// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias ToolboxCli;

using System;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using Xunit;
using CliProgram = ToolboxCli::UnrealToolbox.Cli.Program;

namespace UnrealToolbox.Tests
{
	public partial class ToolManifestCliTests
	{
		public static TheoryData<string, bool> ManifestValidationCases => new TheoryData<string, bool>
		{
			{ "managed-valid", true },
			{ "tool-owned-valid", true },
			{ "adapter-v2-windows", true },
			{ "adapter-v2-macos", true },
			{ "adapter-v2-replacement", false },
			{ "managed-wrong-kind", false },
			{ "tool-owned-wrong-kind", false },
			{ "version-0", false },
			{ "version-2", false },
			{ "version-2147483647", false },
			{ "owner-empty", false },
			{ "owner-unknown", false },
			{ "owner-managed", false },
			{ "owner-Tool", false },
			{ "path-drive", true },
			{ "path-unc", true },
			{ "path-env", true },
			{ "path-forward", true },
			{ "path-relative", false },
			{ "path-bare", false },
			{ "path-drive-relative", false },
			{ "path-unc-incomplete", false },
			{ "path-dll", false },
			{ "path-ads", false },
			{ "path-newline", false },
			{ "id-single", true },
			{ "id-mixed", true },
			{ "id-length64", true },
			{ "id-length65", false },
			{ "id-start-dot", false },
			{ "id-end-dot", false },
			{ "id-traversal", false },
			{ "id-space", false },
			{ "bare-launch", true },
			{ "owner-script-launch", true },
			{ "launch-path-with-spaces", true },
			{ "default-launch", true },
			{ "empty-launch-file", false },
			{ "null-launch-file", false },
			{ "whitespace-launch-file", false },
			{ "unicode-whitespace-launch-file", false },
			{ "default-profile-launch", true },
			{ "empty-profile-launch-file", false },
			{ "null-profile-launch-file", false },
			{ "whitespace-profile-launch-file", false },
			{ "whitespace-owner-command-file", false },
			{ "whitespace-uninstall-command-file", false },
			{ "file-version-without-installer", true },
			{ "product-version-without-installer", true },
			{ "arp-version-without-installer", true },
			{ "msi-version-without-installer", false },
			{ "msi-owner", false },
			{ "update-command", false },
			{ "two-setup-actions", false },
			{ "http-setup", false },
			{ "credential-setup", false },
			{ "blank-name", false },
			{ "padded-revision", false },
			{ "blank-owner-name", false },
			{ "upper-https", true },
			{ "query-at", true },
			{ "discovery-only", true },
			{ "owner-command", true },
			{ "existing-profiles", true },
			{ "url-space", false },
			{ "description-null", false },
		};

		[Theory]
		[MemberData(nameof(ManifestValidationCases))]
		public async Task ManifestValidationMatchesExpectedResult(string scenario, bool expectedValid)
		{
			string kind = scenario is "managed-valid" or "tool-owned-wrong-kind" ? "managed" : "tool-owned";
			JsonObject document = CreateDocument(scenario);
			DirectoryInfo directory = Directory.CreateTempSubdirectory("Toolbox manifest CLI ");
			try
			{
				string file = Path.Combine(directory.FullName, "Toolbox.json");
				await File.WriteAllTextAsync(file, document.ToJsonString());
				(int exitCode, string output, string error) = await RunCliAsync("manifest", "validate", file, "--kind", kind);
				Assert.True(exitCode == (expectedValid ? 0 : 1), $"CLI disagrees for {scenario}, exit {exitCode}: {output}{error}");
				Assert.False(String.IsNullOrWhiteSpace(output + error));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("managed")]
		[InlineData("tool-owned")]
		public async Task SchemaFileOutputMatchesStandardOutput(string kind)
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("Toolbox schema CLI ");
			try
			{
				string file = Path.Combine(directory.FullName, "manifest.schema.json");
				(int stdoutExit, string schema, string stdoutError) = await RunCliAsync("manifest", "schema", "--kind", kind);
				(int fileExit, string output, string error) = await RunCliAsync("manifest", "schema", "--kind", kind, "--out", file);
				Assert.True(stdoutExit == 0, stdoutError);
				Assert.True(fileExit == 0, output + error);
				Assert.Empty(stdoutError);
				Assert.Empty(error);
				Assert.True(JsonNode.DeepEquals(JsonNode.Parse(schema), JsonNode.Parse(await File.ReadAllTextAsync(file))));
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Fact]
		public async Task OmittedKindPreservesManagedSchemaAndValidation()
		{
			(int defaultExit, string defaultSchema, string defaultError) = await RunCliAsync("manifest", "schema");
			(int managedExit, string managedSchema, string managedError) = await RunCliAsync("manifest", "schema", "--kind", "managed");
			Assert.Equal(0, defaultExit);
			Assert.Equal(0, managedExit);
			Assert.Empty(defaultError);
			Assert.Empty(managedError);
			Assert.True(JsonNode.DeepEquals(JsonNode.Parse(defaultSchema), JsonNode.Parse(managedSchema)));
			DirectoryInfo directory = Directory.CreateTempSubdirectory("Toolbox manifest default ");
			try
			{
				string file = Path.Combine(directory.FullName, "Toolbox.json");
				await File.WriteAllTextAsync(file, CreateDocument("managed-valid").ToJsonString());
				Assert.Equal(0, (await RunCliAsync("manifest", "validate", file)).ExitCode);
				await File.WriteAllTextAsync(file, CreateDocument("tool-owned-valid").ToJsonString());
				Assert.Equal(1, (await RunCliAsync("manifest", "validate", file)).ExitCode);
			}
			finally
			{
				directory.Delete(true);
			}
		}

		[Theory]
		[InlineData("schema", "unknown")]
		[InlineData("schema", "")]
		[InlineData("validate", "unknown")]
		[InlineData("validate", "")]
		public async Task InvalidManifestKindReturnsUsageFailure(string command, string kind)
		{
			string[] arguments = kind.Length == 0
				? new[] { "manifest", command, "--kind" }
				: new[] { "manifest", command, "--kind", kind };
			(int exitCode, string output, string error) = await RunCliAsync(arguments);
			Assert.Equal(1, exitCode);
			Assert.Contains("--kind", output + error);
		}

		static JsonObject CreateDocument(string scenario)
		{
			if (scenario is "managed-valid" or "managed-wrong-kind")
			{
				return JsonNode.Parse("""{"manualInstall":true,"runCommand":{"fileName":"Tool.exe"}}""")!.AsObject();
			}
			JsonObject document = Assert.IsType<JsonObject>(JsonSerializer.SerializeToNode(ToolOwnedDescriptorFixture.Create(), ToolManifestJson.SerializerOptions));
			JsonObject external = document["externalInstallation"]!.AsObject();
			JsonObject launch = document["runCommand"]!.AsObject();
			switch (scenario)
			{
				case "tool-owned-valid":
				case "tool-owned-wrong-kind": break;
				case "adapter-v2-windows":
				case "adapter-v2-macos":
				case "adapter-v2-replacement":
					document["contractVersion"] = 2;
					document["platform"] = scenario == "adapter-v2-macos" ? "macos" : "windows";
					external.Remove("executablePath");
					external["adapterId"] = "codex";
					if (scenario == "adapter-v2-replacement")
					{
						document["installCommand"] = new JsonObject { ["fileName"] = "replacement.exe" };
					}
					break;
				case "version-0": document["contractVersion"] = 0; break;
				case "version-2": document["contractVersion"] = 2; break;
				case "version-2147483647": document["contractVersion"] = Int32.MaxValue; break;
				case "owner-empty": document["lifecycleOwner"] = ""; break;
				case "owner-unknown": document["lifecycleOwner"] = "unknown"; break;
				case "owner-managed": document["lifecycleOwner"] = "managed"; break;
				case "owner-Tool": document["lifecycleOwner"] = "Tool"; break;
				case "path-drive": external["executablePath"] = @"C:\Tool\Tool.exe"; break;
				case "path-unc": external["executablePath"] = @"\\server\share\Tool.exe"; break;
				case "path-env": external["executablePath"] = @"%ProgramFiles(x86)%\Tool\Tool.EXE"; break;
				case "path-forward": external["executablePath"] = "C:/Tool/Tool.exe"; break;
				case "path-relative": external["executablePath"] = @"Tool\Tool.exe"; break;
				case "path-bare": external["executablePath"] = "Tool.exe"; break;
				case "path-drive-relative": external["executablePath"] = "C:Tool.exe"; break;
				case "path-unc-incomplete": external["executablePath"] = @"\\Tool.exe"; break;
				case "path-dll": external["executablePath"] = @"C:\Tool\Tool.dll"; break;
				case "path-ads": external["executablePath"] = @"C:\Tool.exe:stream.exe"; break;
				case "path-newline": external["executablePath"] = "C:\\Tool.exe\n"; break;
				case "id-single": document["id"] = "a"; break;
				case "id-mixed": document["id"] = "Tool.Owner-1_test"; break;
				case "id-length64": document["id"] = new string('a', 64); break;
				case "id-length65": document["id"] = new string('a', 65); break;
				case "id-start-dot": document["id"] = ".tool"; break;
				case "id-end-dot": document["id"] = "tool."; break;
				case "id-traversal": document["id"] = "../tool"; break;
				case "id-space": document["id"] = "tool name"; break;
				case "bare-launch": launch["fileName"] = "OwnerLauncher.exe"; break;
				case "owner-script-launch": launch["fileName"] = @"scripts\owner.cmd"; break;
				case "launch-path-with-spaces": launch["fileName"] = @"C:\Program Files\Owner Tool\Tool.exe"; break;
				case "default-launch": document["runCommand"] = new JsonObject(); break;
				case "empty-launch-file": launch["fileName"] = ""; break;
				case "null-launch-file": launch["fileName"] = null; break;
				case "whitespace-launch-file": launch["fileName"] = " "; break;
				case "unicode-whitespace-launch-file":
					launch["fileName"] = "\t\n\v\f\r \u0085\u00A0\u1680\u2000\u2001\u2002\u2003\u2004"
						+ "\u2005\u2006\u2007\u2008\u2009\u200A\u2028\u2029\u202F\u205F\u3000";
					break;
				case "default-profile-launch": document["runCommand"] = JsonNode.Parse("""[{},{}]"""); break;
				case "empty-profile-launch-file": document["runCommand"] = JsonNode.Parse("""[{"fileName":"Tool.exe"},{"fileName":""}]"""); break;
				case "null-profile-launch-file": document["runCommand"] = JsonNode.Parse("""[{"fileName":"Tool.exe"},{"fileName":null}]"""); break;
				case "whitespace-profile-launch-file": document["runCommand"] = JsonNode.Parse("""[{"fileName":"Tool.exe"},{"fileName":" \t\r\n"}]"""); break;
				case "whitespace-owner-command-file":
					external.Remove("setupUrl");
					document["installCommand"] = new JsonObject { ["fileName"] = " " };
					break;
				case "whitespace-uninstall-command-file": document["uninstallCommand"] = new JsonObject { ["fileName"] = " " }; break;
				case "file-version-without-installer": document["installedVersion"] = new JsonObject { ["windowsFileVersionPath"] = @"%LOCALAPPDATA%\Tool\Tool.exe" }; break;
				case "product-version-without-installer": document["installedVersion"] = new JsonObject { ["windowsProductVersionPath"] = @"%LOCALAPPDATA%\Tool\Tool.exe" }; break;
				case "arp-version-without-installer": document["installedVersion"] = JsonNode.Parse("""{"windowsArpDisplayVersion":{"hive":"currentUser","view":"registry64","key":"Tool"}}"""); break;
				case "msi-version-without-installer": document["installedVersion"] = new JsonObject { ["windowsMsiProductVersion"] = true }; break;
				case "msi-owner": document["installer"] = JsonNode.Parse("""{"type":"msi","path":"Tool.msi","productCode":"{12345678-1234-1234-1234-123456789ABC}"}"""); break;
				case "update-command": document["updateCommand"] = new JsonObject { ["fileName"] = "update.exe" }; break;
				case "two-setup-actions": document["installCommand"] = new JsonObject { ["fileName"] = "setup.exe" }; break;
				case "http-setup": external["setupUrl"] = "http://example.invalid/setup"; break;
				case "credential-setup": external["setupUrl"] = "https://user:password@example.invalid/setup"; break;
				case "blank-name": document["name"] = " "; break;
				case "padded-revision": document["revision"] = " integration-1 "; break;
				case "blank-owner-name": external["ownerName"] = " "; break;
				case "upper-https": external["setupUrl"] = "HTTPS://example.invalid/setup"; break;
				case "query-at": external["setupUrl"] = "https://example.invalid?contact=a@b.invalid"; break;
				case "discovery-only": external.Remove("setupUrl"); break;
				case "owner-command":
					external.Remove("setupUrl");
					document["installCommand"] = JsonNode.Parse("""{"fileName":"powershell.exe","arguments":["-NoProfile","-Command","owner-controlled-setup"]}""");
					break;
				case "existing-profiles":
					document["runCommand"] = JsonNode.Parse("""[{"name":"Application","fileName":"C:\\Tool\\Tool.exe"},{"name":"Owner launcher","fileName":"OwnerLauncher.exe","arguments":["one","two words"]}]""");
					break;
				case "url-space": external["setupUrl"] = "https://example.invalid/a b"; break;
				case "description-null": document["description"] = null; break;
				default: throw new ArgumentException("Unknown manifest scenario.", nameof(scenario));
			}
			return document;
		}

		static async Task<(int ExitCode, string Output, string Error)> RunCliAsync(params string[] arguments)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(Environment.GetEnvironmentVariable("DOTNET_HOST_PATH") ?? "dotnet")
			{
				UseShellExecute = false,
				CreateNoWindow = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
			};
			startInfo.ArgumentList.Add(typeof(CliProgram).Assembly.Location);
			foreach (string argument in arguments)
			{
				startInfo.ArgumentList.Add(argument);
			}
			using Process process = Process.Start(startInfo) ?? throw new InvalidOperationException("Could not start the CLI test process.");
			try
			{
				Task<string> output = process.StandardOutput.ReadToEndAsync();
				Task<string> error = process.StandardError.ReadToEndAsync();
				await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				return (process.ExitCode, await output, await error);
			}
			finally
			{
				if (!process.HasExited)
				{
					process.Kill(entireProcessTree: true);
					await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				}
			}
		}
	}
}
