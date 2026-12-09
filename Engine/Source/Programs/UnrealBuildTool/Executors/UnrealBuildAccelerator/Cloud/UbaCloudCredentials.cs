// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// A secret value (a key, a session token, a UBA session crypto key). ToString() never shows it, so a secret that reaches
	/// a log, an exception message or a string interpolation by mistake prints as a placeholder. Every secret created here is
	/// also registered with <see cref="UbaCloudRedactor"/>, which scrubs it from any text UBA Cloud logs.
	/// </summary>
	sealed class UbaCloudSecret
	{
		readonly string _value;

		public UbaCloudSecret(string value)
		{
			_value = value ?? String.Empty;
			UbaCloudRedactor.Register(_value);
		}

		/// <summary>True when the secret holds no characters.</summary>
		public bool IsEmpty => _value.Length == 0;

		/// <summary>The secret itself, only for the request signer and the keychain. Never log it.</summary>
		public string Reveal() => _value;

		/// <inheritdoc/>
		public override string ToString() => "<redacted>";
	}

	/// <summary>
	/// Removes every registered secret from a text before UBA Cloud writes it anywhere (logs, exceptions, the UBT summary).
	/// </summary>
	static class UbaCloudRedactor
	{
		static readonly ConcurrentDictionary<string, byte> s_secrets = new(StringComparer.Ordinal);

		/// <summary>Remember a secret (short values are ignored: they would scrub ordinary words).</summary>
		public static void Register(string secret)
		{
			if (!String.IsNullOrEmpty(secret) && secret.Length >= 8)
			{
				s_secrets.TryAdd(secret, 0);
			}
		}

		/// <summary>The text with every registered secret replaced by a placeholder.</summary>
		public static string Redact(string? text)
		{
			if (String.IsNullOrEmpty(text))
			{
				return text ?? String.Empty;
			}
			foreach (string secret in s_secrets.Keys)
			{
				if (text.Contains(secret, StringComparison.Ordinal))
				{
					text = text.Replace(secret, "<redacted>", StringComparison.Ordinal);
				}
			}
			return text;
		}

		/// <summary>For tests only: forget every registered secret.</summary>
		internal static void Clear() => s_secrets.Clear();
	}

	/// <summary>
	/// AWS credentials for UBA Cloud. The secret parts are <see cref="UbaCloudSecret"/>s.
	/// </summary>
	sealed record UbaCloudAwsCredentials(string AccessKeyId, UbaCloudSecret SecretAccessKey, UbaCloudSecret? SessionToken, string Source, DateTimeOffset? Expiration)
	{
		/// <summary>Long-lived keys start with AKIA; temporary (STS, SSO) ones with ASIA.</summary>
		public bool IsTemporary => SessionToken != null && !SessionToken.IsEmpty;

		/// <inheritdoc/>
		public override string ToString() => $"AWS credentials from {Source} (key id {MaskKeyId(AccessKeyId)}{(IsTemporary ? ", temporary" : "")})";

		/// <summary>A key id with all but its first four and last four characters hidden.</summary>
		public static string MaskKeyId(string keyId) => keyId.Length <= 8 ? "****" : $"{keyId[..4]}...{keyId[^4..]}";
	}

	/// <summary>
	/// Where a pasted key is kept between sessions. The default on Windows is the user's Credential Manager (DPAPI-protected,
	/// per user). Tests use <see cref="UbaCloudMemoryCredentialStore"/>.
	/// </summary>
	interface IUbaCloudCredentialStore
	{
		/// <summary>(user name, secret) stored under target, or null.</summary>
		(string UserName, UbaCloudSecret Secret)? Read(string target);

		/// <summary>Store or replace the entry.</summary>
		void Write(string target, string userName, UbaCloudSecret secret);

		/// <summary>Delete the entry; true when one existed.</summary>
		bool Delete(string target);

		/// <summary>True when entries outlive this process (an OS keychain), false for an in-memory store.</summary>
		bool IsPersistent { get; }
	}

	/// <summary>An in-memory credential store (tests, and platforms without a keychain implementation yet).</summary>
	sealed class UbaCloudMemoryCredentialStore : IUbaCloudCredentialStore
	{
		readonly Dictionary<string, (string, UbaCloudSecret)> _entries = new(StringComparer.OrdinalIgnoreCase);

		/// <inheritdoc/>
		public (string UserName, UbaCloudSecret Secret)? Read(string target) => _entries.TryGetValue(target, out (string, UbaCloudSecret) entry) ? entry : null;

		/// <inheritdoc/>
		public void Write(string target, string userName, UbaCloudSecret secret) => _entries[target] = (userName, secret);

		/// <inheritdoc/>
		public bool Delete(string target) => _entries.Remove(target);

		/// <inheritdoc/>
		public bool IsPersistent => false;
	}

	/// <summary>
	/// Windows Credential Manager (generic credentials, CRED_PERSIST_LOCAL_MACHINE: this user on this machine, protected by
	/// DPAPI). Nothing is written to files, the registry or UBT's config.
	/// </summary>
	[SupportedOSPlatform("windows")]
	sealed class UbaCloudWindowsCredentialStore : IUbaCloudCredentialStore
	{
		const uint CRED_TYPE_GENERIC = 1;
		const uint CRED_PERSIST_LOCAL_MACHINE = 2;

		[StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
		struct CREDENTIAL
		{
			public uint Flags;
			public uint Type;
			public string TargetName;
			public string? Comment;
			public System.Runtime.InteropServices.ComTypes.FILETIME LastWritten;
			public uint CredentialBlobSize;
			public IntPtr CredentialBlob;
			public uint Persist;
			public uint AttributeCount;
			public IntPtr Attributes;
			public string? TargetAlias;
			public string UserName;
		}

		[DllImport("advapi32.dll", EntryPoint = "CredReadW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern bool CredRead(string target, uint type, uint reservedFlag, out IntPtr credential);

		[DllImport("advapi32.dll", EntryPoint = "CredWriteW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern bool CredWrite(ref CREDENTIAL credential, uint flags);

		[DllImport("advapi32.dll", EntryPoint = "CredDeleteW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern bool CredDelete(string target, uint type, uint flags);

		[DllImport("advapi32.dll", SetLastError = false)]
		static extern void CredFree(IntPtr buffer);

		/// <inheritdoc/>
		public (string UserName, UbaCloudSecret Secret)? Read(string target)
		{
			if (!CredRead(target, CRED_TYPE_GENERIC, 0, out IntPtr ptr))
			{
				return null;
			}
			try
			{
				CREDENTIAL cred = Marshal.PtrToStructure<CREDENTIAL>(ptr);
				byte[] blob = new byte[cred.CredentialBlobSize];
				Marshal.Copy(cred.CredentialBlob, blob, 0, blob.Length);
				string secret = UbaCloudCredentials.DecodeWindowsBlob(blob);
				Array.Clear(blob);
				return (cred.UserName ?? String.Empty, new UbaCloudSecret(secret));
			}
			finally
			{
				CredFree(ptr);
			}
		}

		/// <inheritdoc/>
		public void Write(string target, string userName, UbaCloudSecret secret)
		{
			byte[] blob = Encoding.UTF8.GetBytes(secret.Reveal());
			if (blob.Length > UbaCloudCredentials.WindowsMaxBlobBytes)
			{
				Array.Clear(blob);
				throw new IOException($"The secret for {target} is {blob.Length} bytes; Windows Credential Manager keeps at most {UbaCloudCredentials.WindowsMaxBlobBytes}");
			}
			IntPtr buffer = Marshal.AllocHGlobal(blob.Length);
			try
			{
				Marshal.Copy(blob, 0, buffer, blob.Length);
				CREDENTIAL cred = new()
				{
					Type = CRED_TYPE_GENERIC,
					TargetName = target,
					Comment = "Unreal Build Accelerator cloud helpers (UBT -Mode=UbaCloud)",
					CredentialBlobSize = (uint)blob.Length,
					CredentialBlob = buffer,
					Persist = CRED_PERSIST_LOCAL_MACHINE,
					UserName = userName,
				};
				if (!CredWrite(ref cred, 0))
				{
					throw new IOException($"CredWrite failed for {target} (Win32 error {Marshal.GetLastWin32Error()})");
				}
			}
			finally
			{
				Array.Clear(blob);
				Marshal.FreeHGlobal(buffer);
			}
		}

		/// <inheritdoc/>
		public bool Delete(string target) => CredDelete(target, CRED_TYPE_GENERIC, 0);

		/// <inheritdoc/>
		public bool IsPersistent => true;
	}

	/// <summary>
	/// Finds the cloud credentials for a UBA Cloud session without ever writing a secret to a file, log, command line or
	/// helper. AWS order: an explicit profile or SSO session (through the AWS CLI's export-credentials, which also
	/// covers AssumeRole and IAM Identity Center), then the standard environment variables, then a key stored earlier in the
	/// OS keychain by <see cref="StoreAwsKey"/>. Root credentials are refused once the caller identity is known
	/// (<see cref="IsRootArn"/>).
	/// </summary>
	static class UbaCloudCredentials
	{
		/// <summary>Keychain entry name for an install's AWS key.</summary>
		public static string AwsTarget(string installId) => $"UnrealBuildAccelerator/Cloud/Aws/{installId}";

		/// <summary>CRED_MAX_CREDENTIAL_BLOB_SIZE: the largest secret Windows Credential Manager accepts, in bytes.</summary>
		public const int WindowsMaxBlobBytes = 5 * 512;

		/// <summary>
		/// The text of a secret stored in Windows Credential Manager: UTF-8, or UTF-16 for entries written before secrets were
		/// stored as UTF-8. Text secrets never contain a NUL character, so a NUL byte means UTF-16.
		/// </summary>
		/// <param name="blob">The stored bytes</param>
		/// <returns>The secret</returns>
		public static string DecodeWindowsBlob(byte[] blob) => Array.IndexOf(blob, (byte)0) >= 0 ? Encoding.Unicode.GetString(blob) : Encoding.UTF8.GetString(blob);

		/// <summary>
		/// The parts of a GCP service-account key JSON that signing a token needs (client_email, private_key, token_uri), as
		/// compact JSON: the whole key file does not fit in one Windows credential.
		/// </summary>
		/// <param name="keyJson">The service-account key JSON GCP gave the user</param>
		/// <returns>The compact key JSON, or null when client_email or private_key is missing or not a string</returns>
		public static string? CompactGcpKey(string keyJson)
		{
			JsonNode? key;
			try
			{
				key = JsonNode.Parse(keyJson);
			}
			catch (JsonException)
			{
				return null;
			}
			string? email = StringValue(key?["client_email"]);
			string? privateKey = StringValue(key?["private_key"]);
			if (String.IsNullOrEmpty(email) || String.IsNullOrEmpty(privateKey))
			{
				return null;
			}
			JsonObject compact = new() { ["client_email"] = email, ["private_key"] = privateKey };
			string? tokenUri = StringValue(key?["token_uri"]);
			if (tokenUri != null)
			{
				compact["token_uri"] = tokenUri;
			}
			return compact.ToJsonString();
		}

		/// <summary>A JSON node's string value, or null when it is missing or not a string.</summary>
		/// <param name="node">The node</param>
		/// <returns>The string, or null</returns>
		static string? StringValue(JsonNode? node) => node is JsonValue value && value.TryGetValue(out string? text) ? text : null;

		/// <summary>The default credential store of this machine.</summary>
		public static IUbaCloudCredentialStore DefaultStore()
		{
			if (OperatingSystem.IsWindows())
			{
				return new UbaCloudWindowsCredentialStore();
			}
			// macOS Keychain and libsecret come later (a follow-up); until then nothing is persisted elsewhere.
			return new UbaCloudMemoryCredentialStore();
		}

		/// <summary>
		/// Resolve AWS credentials. Returns null (and logs why) when none is found; never logs a secret.
		/// </summary>
		public static async Task<UbaCloudAwsCredentials?> ResolveAwsAsync(string? profile, string installId, IUbaCloudCredentialStore store,
			ILogger logger, IReadOnlyDictionary<string, string?>? environment = null, Func<string, CancellationToken, Task<string?>>? runAwsCli = null,
			CancellationToken cancellationToken = default)
		{
			environment ??= ReadEnvironment();
			runAwsCli ??= RunAwsCliExportAsync;

			string? effectiveProfile = !String.IsNullOrEmpty(profile) ? profile : Get(environment, "AWS_PROFILE");
			if (!String.IsNullOrEmpty(effectiveProfile))
			{
				string? json = await runAwsCli(effectiveProfile, cancellationToken);
				UbaCloudAwsCredentials? fromCli = json == null ? null : ParseProcessCredentials(json, $"AWS profile '{effectiveProfile}'");
				if (fromCli != null)
				{
					return fromCli;
				}
				logger.LogInformation("UbaCloud: no credentials from AWS profile '{Profile}' (run `aws sso login --profile {Profile}` if it is an SSO profile)", effectiveProfile, effectiveProfile);
			}

			string? keyId = Get(environment, "AWS_ACCESS_KEY_ID");
			string? secret = Get(environment, "AWS_SECRET_ACCESS_KEY");
			if (!String.IsNullOrEmpty(keyId) && !String.IsNullOrEmpty(secret))
			{
				string? token = Get(environment, "AWS_SESSION_TOKEN");
				return new UbaCloudAwsCredentials(keyId, new UbaCloudSecret(secret), String.IsNullOrEmpty(token) ? null : new UbaCloudSecret(token), "environment variables", null);
			}

			(string UserName, UbaCloudSecret Secret)? stored = store.Read(AwsTarget(installId));
			if (stored != null && !String.IsNullOrEmpty(stored.Value.UserName))
			{
				return new UbaCloudAwsCredentials(stored.Value.UserName, stored.Value.Secret, null, "the OS keychain", null);
			}

			logger.LogInformation("UbaCloud: no AWS credentials (profile/SSO, AWS_ACCESS_KEY_ID/AWS_SECRET_ACCESS_KEY, or a key stored with -Mode=UbaCloud -Setup)");
			return null;
		}

		/// <summary>Keep a pasted key in the OS keychain (never in a file).</summary>
		public static void StoreAwsKey(IUbaCloudCredentialStore store, string installId, string accessKeyId, UbaCloudSecret secretAccessKey)
		{
			if (!IsPlausibleAwsKeyId(accessKeyId))
			{
				throw new ArgumentException($"'{UbaCloudAwsCredentials.MaskKeyId(accessKeyId)}' is not an AWS access key id (AKIA... or ASIA..., 16-128 characters)", nameof(accessKeyId));
			}
			store.Write(AwsTarget(installId), accessKeyId, secretAccessKey);
		}

		/// <summary>Remove a stored key (teardown).</summary>
		public static bool DeleteAwsKey(IUbaCloudCredentialStore store, string installId) => store.Delete(AwsTarget(installId));

		/// <summary>True for an access key id shape (AKIA/ASIA prefix, uppercase letters and digits).</summary>
		public static bool IsPlausibleAwsKeyId(string keyId)
		{
			if (String.IsNullOrEmpty(keyId) || keyId.Length < 16 || keyId.Length > 128)
			{
				return false;
			}
			if (!keyId.StartsWith("AKIA", StringComparison.Ordinal) && !keyId.StartsWith("ASIA", StringComparison.Ordinal))
			{
				return false;
			}
			foreach (char c in keyId)
			{
				if (!(c is >= 'A' and <= 'Z' || c is >= '0' and <= '9'))
				{
					return false;
				}
			}
			return true;
		}

		/// <summary>True for the account root user's ARN (arn:aws:iam::123456789012:root), which UBA Cloud refuses.</summary>
		public static bool IsRootArn(string arn) => arn.StartsWith("arn:", StringComparison.Ordinal) && arn.EndsWith(":root", StringComparison.Ordinal);

		/// <summary>
		/// Parse the AWS CLI's credential_process JSON ({"Version":1,"AccessKeyId":...,"SecretAccessKey":...,"SessionToken":...,
		/// "Expiration":...}). Returns null for anything else.
		/// </summary>
		public static UbaCloudAwsCredentials? ParseProcessCredentials(string json, string source)
		{
			try
			{
				using JsonDocument doc = JsonDocument.Parse(json);
				JsonElement root = doc.RootElement;
				if (root.ValueKind != JsonValueKind.Object || !root.TryGetProperty("AccessKeyId", out JsonElement keyId) || !root.TryGetProperty("SecretAccessKey", out JsonElement secret))
				{
					return null;
				}
				string? keyIdText = keyId.GetString();
				string? secretText = secret.GetString();
				if (String.IsNullOrEmpty(keyIdText) || String.IsNullOrEmpty(secretText))
				{
					return null;
				}
				UbaCloudSecret? token = root.TryGetProperty("SessionToken", out JsonElement t) && !String.IsNullOrEmpty(t.GetString()) ? new UbaCloudSecret(t.GetString()!) : null;
				DateTimeOffset? expiration = root.TryGetProperty("Expiration", out JsonElement e) && DateTimeOffset.TryParse(e.GetString(), out DateTimeOffset exp) ? exp : null;
				return new UbaCloudAwsCredentials(keyIdText, new UbaCloudSecret(secretText), token, source, expiration);
			}
			catch (JsonException)
			{
				return null;
			}
		}

		/// <summary>
		/// Read a key from the console without echo (one '*' per character). Returns null when the console is redirected:
		/// UBA Cloud never reads a key from a pipe or a command line.
		/// </summary>
		public static UbaCloudSecret? PromptMasked(string prompt)
		{
			if (Console.IsInputRedirected)
			{
				return null;
			}
			Console.Write(prompt);
			StringBuilder text = new();
			for (; ; )
			{
				ConsoleKeyInfo key = Console.ReadKey(intercept: true);
				if (key.Key == ConsoleKey.Enter)
				{
					break;
				}
				if (key.Key == ConsoleKey.Backspace)
				{
					if (text.Length > 0)
					{
						text.Length--;
						Console.Write("\b \b");
					}
					continue;
				}
				if (!Char.IsControl(key.KeyChar))
				{
					text.Append(key.KeyChar);
					Console.Write('*');
				}
			}
			Console.WriteLine();
			UbaCloudSecret secret = new(text.ToString());
			text.Clear();
			return secret;
		}

		static string? Get(IReadOnlyDictionary<string, string?> environment, string name) => environment.TryGetValue(name, out string? value) ? value : null;

		static Dictionary<string, string?> ReadEnvironment()
		{
			Dictionary<string, string?> result = new(StringComparer.OrdinalIgnoreCase);
			foreach (string name in new[] { "AWS_PROFILE", "AWS_ACCESS_KEY_ID", "AWS_SECRET_ACCESS_KEY", "AWS_SESSION_TOKEN" })
			{
				result[name] = Environment.GetEnvironmentVariable(name);
			}
			return result;
		}

		/// <summary>
		/// `aws configure export-credentials --profile P --format process`: the CLI resolves SSO, AssumeRole and profile chains
		/// and prints the result on stdout, which is parsed and never logged. Null when the CLI is missing or fails.
		/// </summary>
		static async Task<string?> RunAwsCliExportAsync(string profile, CancellationToken cancellationToken)
		{
			ProcessStartInfo info = new("aws")
			{
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
				CreateNoWindow = true,
			};
			foreach (string arg in new[] { "configure", "export-credentials", "--profile", profile, "--format", "process" })
			{
				info.ArgumentList.Add(arg);
			}
			try
			{
				using Process? process = Process.Start(info);
				if (process == null)
				{
					return null;
				}
				Task<string> stdout = process.StandardOutput.ReadToEndAsync(cancellationToken);
				Task<string> stderr = process.StandardError.ReadToEndAsync(cancellationToken);
				await process.WaitForExitAsync(cancellationToken);
				string output = await stdout;
				await stderr; // drained, never shown: it can echo profile settings
				return process.ExitCode == 0 ? output : null;
			}
			catch (System.ComponentModel.Win32Exception)
			{
				return null; // no AWS CLI on PATH
			}
		}
	}
}
