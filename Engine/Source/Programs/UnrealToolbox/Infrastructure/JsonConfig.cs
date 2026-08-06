// Copyright Epic Games, Inc. All Rights Reserved.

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
			if (!FileReference.Exists(_file))
			{
				_data = Array.Empty<byte>();
				_loadFailed = false;
				_loadException = null;
				return false;
			}

			try
			{
				byte[] data = FileReference.ReadAllBytes(_file);
				if (_loadFailed || !data.SequenceEqual(_data))
				{
					string text = FileReference.ReadAllText(_file, Encoding.UTF8);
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
					using (FileTransactionStream stream = FileTransaction.OpenWrite(_file))
					{
						stream.Write(data);
						stream.CompleteTransaction();
					}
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
