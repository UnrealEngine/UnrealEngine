// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;

namespace UnrealToolbox
{
	/// <summary>The exclusive maintenance handle was refused before changing the receipt.</summary>
	internal sealed class ToolboxMsiGateBusyException(IOException exception) : IOException("Quit the application before retrying MSI maintenance.", exception)
	{
	}

	/// <summary>Cooperating per-user application admission and one native MSI operation receipt.</summary>
	internal sealed class ToolboxMsiGate : IDisposable
	{
		const string Header = "toolbox-msi-gate-v1\n";
		readonly FileStream _stream;
		readonly Guid _operationId;

		ToolboxMsiGate(FileStream stream, Guid operationId)
		{
			_stream = stream;
			_operationId = operationId;
		}

		internal static string GetPath(string toolId, string? directory = null)
		{
			if (String.IsNullOrEmpty(toolId) || toolId.Length > 128
				|| toolId[0] is not (>= 'a' and <= 'z' or >= '0' and <= '9')
				|| toolId.Any(character => character is not (>= 'a' and <= 'z' or >= '0' and <= '9' or '-' or '_')))
			{
				throw new ArgumentException("The Toolbox-owned MSI tool ID must contain lowercase ASCII letters, digits, hyphens or underscores and begin with a letter or digit.", nameof(toolId));
			}
			string upper = toolId.ToUpperInvariant();
			if (upper is "CON" or "PRN" or "AUX" or "NUL" || (upper.Length == 4 && (upper.StartsWith("COM", StringComparison.Ordinal) || upper.StartsWith("LPT", StringComparison.Ordinal)) && upper[3] is >= '1' and <= '9'))
			{
				throw new ArgumentException("A Windows device name cannot identify an MSI gate.", nameof(toolId));
			}
			return Path.Combine(directory ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
				"Epic Games", "Unreal Toolbox", "Lifecycle"), toolId + ".gate");
		}

		internal static ToolboxMsiGate Begin(string toolId, Guid operationId, bool allowCreate, string? directory = null)
		{
			if (operationId == Guid.Empty)
			{
				throw new ArgumentException("An MSI operation ID is required.", nameof(operationId));
			}
			string path = GetPath(toolId, directory);
			ValidatePath(path, allowMissing: allowCreate);
			if (allowCreate)
			{
				Directory.CreateDirectory(Path.GetDirectoryName(path)!);
			}
			bool created = false;
			FileStream stream;
			if (allowCreate)
			{
				try
				{
					stream = OpenExclusive(path, FileMode.CreateNew);
					created = true;
				}
				catch (IOException) when (File.Exists(path))
				{
					stream = OpenExclusive(path, FileMode.Open);
				}
			}
			else
			{
				stream = OpenExclusive(path, FileMode.Open);
			}
			try
			{
				ValidatePath(path, allowMissing: false);
				if (!created)
				{
					(char state, Guid _) = Read(stream);
					if (state != 'C')
					{
						throw new InvalidOperationException("An incomplete MSI operation blocks application startup and further maintenance.");
					}
				}
				ToolboxMsiGate gate = new ToolboxMsiGate(stream, operationId);
				gate.Write('D');
				return gate;
			}
			catch
			{
				stream.Dispose();
				throw;
			}
		}

		static FileStream OpenExclusive(string path, FileMode mode)
		{
			try
			{
				return new FileStream(path, mode, FileAccess.ReadWrite, FileShare.None);
			}
			catch (IOException exception) when ((exception.HResult & 0xffff) is 32 or 33)
			{
				throw new ToolboxMsiGateBusyException(exception);
			}
		}

		internal static bool AllowsAdmissionRetry(string toolId, bool allowMissing, string? directory = null)
		{
			try
			{
				string path = GetPath(toolId, directory);
				ValidatePath(path, allowMissing);
				using FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
				return Read(stream).State == 'C';
			}
			catch (FileNotFoundException) when (allowMissing)
			{
				return true;
			}
			catch (DirectoryNotFoundException) when (allowMissing)
			{
				return true;
			}
			catch (IOException exception) when ((exception.HResult & 0xffff) is 32 or 33)
			{
				// This is queried only before native INSTALL. Retry admission after the other owner releases its handle, never clear its receipt.
				return true;
			}
			catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
			{
				return false;
			}
		}

		internal static bool HasCleanReceipt(string toolId, Guid operationId, string? directory = null)
		{
			try
			{
				string path = GetPath(toolId, directory);
				ValidatePath(path, allowMissing: false);
				using FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
				(char state, Guid recordedOperation) = Read(stream);
				return state == 'C' && recordedOperation == operationId;
			}
			catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or InvalidOperationException or ArgumentException)
			{
				// Recovery must never infer a completed owner operation from missing or unreadable evidence.
				return false;
			}
		}

		internal void Complete() => Write('C');

		void Write(char state)
		{
			byte[] bytes = Encoding.UTF8.GetBytes($"{Header}{state} {_operationId:N}\n");
			_stream.Position = 0;
			_stream.Write(bytes);
			_stream.SetLength(bytes.Length);
			_stream.Flush(flushToDisk: true);
		}

		static (char State, Guid Operation) Read(FileStream stream)
		{
			if (stream.Length != Header.Length + 35)
			{
				throw new InvalidDataException("The MSI admission receipt is malformed.");
			}
			byte[] bytes = new byte[checked((int)stream.Length)];
			stream.Position = 0;
			stream.ReadExactly(bytes);
			if (bytes.Any(value => value > 127))
			{
				throw new InvalidDataException("The MSI admission receipt is malformed.");
			}
			string text = Encoding.UTF8.GetString(bytes);
			string operation = text.Substring(Header.Length + 2, 32);
			if (!text.StartsWith(Header, StringComparison.Ordinal) || text[Header.Length] is not ('C' or 'D')
				|| text[Header.Length + 1] != ' ' || text[^1] != '\n'
				|| !Guid.TryParseExact(operation, "N", out Guid operationId) || operationId == Guid.Empty
				|| operation != operationId.ToString("N"))
			{
				throw new InvalidDataException("The MSI admission receipt is malformed.");
			}
			return (text[Header.Length], operationId);
		}

		internal static void ValidatePath(string path, bool allowMissing)
		{
			if (!Path.IsPathFullyQualified(path))
			{
				throw new InvalidDataException("MSI admission requires an absolute local path.");
			}
			for (string? current = path; current != null; current = Path.GetDirectoryName(current))
			{
				try
				{
					if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
					{
						throw new InvalidDataException("MSI admission paths must not be links.");
					}
				}
				catch (FileNotFoundException) when (allowMissing) { }
				catch (DirectoryNotFoundException) when (allowMissing) { }
			}
		}

		public void Dispose() => _stream.Dispose();
	}
}
