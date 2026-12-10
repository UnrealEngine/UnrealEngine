// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;

namespace UnrealToolbox
{
	class JsonConfig<T> where T : class, new()
	{
		readonly FileReference _file;
		static readonly JsonSerializerOptions s_jsonSerializerOptions = GetJsonSerializerOptions();
		T _current;
		byte[] _data;
		bool _loadFailed;
		Exception? _loadException;

		public T Current => _current;

		public JsonConfig(FileReference file)
		{
			_file = file;
			_current = new T();
			_data = Array.Empty<byte>();
		}

		static JsonSerializerOptions GetJsonSerializerOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions();
			options.PropertyNamingPolicy = JsonNamingPolicy.CamelCase;
			options.PropertyNameCaseInsensitive = true;
			options.DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull;
			options.AllowTrailingCommas = true;
			options.WriteIndented = true;
			options.Converters.Add(new JsonStringEnumConverter());
			return options;
		}

		public bool LoadSettings(bool throwOnError = false)
		{
			try
			{
				byte[]? data = FileTransaction.ReadAllBytes(_file);
				if (data == null)
				{
					// A failed recovery also returns null, but its saved data must not be overwritten.
					if (FileReference.Exists(new FileReference(_file.FullName + ".incoming")))
					{
						throw new IOException("The pending settings transaction could not be recovered.");
					}
					_data = Array.Empty<byte>();
					_loadFailed = false;
					_loadException = null;
					return false;
				}
				if (_loadFailed || !data.SequenceEqual(_data))
				{
					ReadOnlySpan<byte> jsonData = data;
					if (jsonData.StartsWith(Encoding.UTF8.Preamble))
					{
						jsonData = jsonData[Encoding.UTF8.Preamble.Length..];
					}
					string text = Encoding.UTF8.GetString(jsonData);
					T? settings = JsonSerializer.Deserialize<T>(text, s_jsonSerializerOptions);
					if (settings == null)
					{
						_data = Array.Empty<byte>();
						_loadFailed = false;
						_loadException = null;
						return false;
					}
					_current = settings;
					_data = data;
					_loadFailed = false;
					_loadException = null;
					return true;
				}
			}
			catch (Exception ex)
			{
				_loadFailed = true;
				_loadException = ex;
				if (throwOnError)
				{
					throw;
				}
			}
			return false;
		}

		public bool UpdateSettings(T settings)
			=> UpdateSettings(settings, recoverInterruptedSave: true);

		public bool UpdateSettings(T settings, bool recoverInterruptedSave)
		{
			if (_loadFailed)
			{
				throw new InvalidOperationException("Cannot update settings because the settings file could not be loaded. Reload the settings before saving.", _loadException);
			}

			byte[] data = JsonSerializer.SerializeToUtf8Bytes(settings, s_jsonSerializerOptions);
			if (!data.SequenceEqual(_data) || !FileReference.Exists(_file))
			{
				try
				{
					DirectoryReference.CreateDirectory(_file.Directory);
					// Explicitly rejected saves can use staging that recovery will not replay.
					string incomingFile = _file.FullName + (recoverInterruptedSave ? ".incoming" : ".pending");
					using (FileStream stream = new FileStream(incomingFile, FileMode.Create, FileAccess.Write, FileShare.Read))
					{
						stream.Write(data);
						stream.Flush(flushToDisk: true);
					}
					// Preserve the accepted settings if replacing the staged file fails.
					File.Move(incomingFile, _file.FullName, overwrite: true);
				}
				catch
				{
					_data = Array.Empty<byte>();
					throw;
				}

				_current = settings;
				_data = data;

				return true;
			}
			return false;
		}
	}
}
