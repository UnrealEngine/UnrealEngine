// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.AspNetCore.Mvc;

namespace EpicGames.AspNet
{
	/// <summary>
	/// 
	/// </summary>
	public static class CbConvertersAspNet
	{
		/// <summary>
		/// 
		/// </summary>
		public static void AddAspnetConverters()
		{
			CbConverter.AddConverter(typeof(ProblemDetails), new CbProblemDetailsConverter());
			CbConverter.AddConverter(typeof(ValidationProblemDetails), new CbValidationProblemDetailsConverter());
		}
	}

	/// <summary>
	/// Converter for asp.net problem details type
	/// </summary>
	class CbProblemDetailsConverter : CbConverter<ProblemDetails>
	{
		/// <inheritdoc/>
		public override ProblemDetails Read(CbField field)
		{
			if (!field.IsObject())
			{
				throw new CbException($"Error converting field \"{field.Name}\" to ProblemDetails. Expected CbObject.");
			}

			ProblemDetails result = new ProblemDetails
			{
				Title = field[new Utf8String("title")].AsString(),
				Detail = field[new Utf8String("detail")].AsString(),
				Type = field[new Utf8String("type")].AsString(),
				Instance = field[new Utf8String("instance")].AsString(),
				Status = field[new Utf8String("status")].AsInt32()
			};
			return result;
		}

		/// <inheritdoc/>
		public override void Write(CbWriter writer, ProblemDetails problemDetails)
		{
			writer.WriteObject(ToCbObject(problemDetails));
		}

		/// <inheritdoc/>
		public override void WriteNamed(CbWriter writer, CbFieldName name, ProblemDetails problemDetails)
		{
			writer.WriteField(name, ToCbObject(problemDetails).AsField());
		}

		private static CbObject ToCbObject(ProblemDetails problemDetails)
		{
			CbWriter objectWriter = new CbWriter();
			objectWriter.BeginObject();

			objectWriter.WriteString(new Utf8String("title"), problemDetails.Title);
			if (!String.IsNullOrEmpty(problemDetails.Detail))
			{
				objectWriter.WriteString(new Utf8String("detail"), problemDetails.Detail);
			}

			if (!String.IsNullOrEmpty(problemDetails.Type))
			{
				objectWriter.WriteString(new Utf8String("type"), problemDetails.Type);
			}

			if (!String.IsNullOrEmpty(problemDetails.Instance))
			{
				objectWriter.WriteString(new Utf8String("instance"), problemDetails.Instance);
			}

			if (problemDetails.Status.HasValue)
			{
				objectWriter.WriteInteger(new Utf8String("status"), problemDetails.Status.Value);
			}

			objectWriter.EndObject();

			return objectWriter.ToObject();
		}
	}

	class CbValidationProblemDetailsConverter : CbConverter<ValidationProblemDetails>
	{
		/// <inheritdoc/>
		public override ValidationProblemDetails Read(CbField field)
		{
			if (!field.IsObject())
			{
				throw new CbException($"Error converting field \"{field.Name}\" to ValidationProblemDetails. Expected CbObject.");
			}

			Dictionary<string, string[]> errors = new Dictionary<string, string[]>();

			foreach (CbField error in field[new Utf8String("errors")].AsObject())
			{
				List<string> errorValuesList = new List<string>();
				
				foreach (CbField errorValue in error.AsArray())
				{
					errorValuesList.Add(errorValue.AsString());
				}
				
				errors[error.Name.ToString()] = errorValuesList.ToArray();
			}

			ValidationProblemDetails result = new ValidationProblemDetails
			{
				Title = field[new Utf8String("title")].AsString(),
				Detail = field[new Utf8String("detail")].AsString(),
				Type = field[new Utf8String("type")].AsString(),
				Instance = field[new Utf8String("instance")].AsString(),
				Status = field[new Utf8String("status")].AsInt32(),
				Errors = errors
			};
			return result;
		}

		/// <inheritdoc/>
		public override void Write(CbWriter writer, ValidationProblemDetails validationProblemDetails)
		{
			writer.WriteObject(ToCbObject(validationProblemDetails));
		}

		/// <inheritdoc/>
		public override void WriteNamed(CbWriter writer, CbFieldName name, ValidationProblemDetails validationProblemDetails)
		{
			writer.WriteField(name, ToCbObject(validationProblemDetails).AsField());
		}

		private static CbObject ToCbObject(ValidationProblemDetails validationProblemDetails)
		{
			CbWriter objectWriter = new CbWriter();
			objectWriter.BeginObject();

			objectWriter.WriteString(new Utf8String("title"), validationProblemDetails.Title);
			if (!String.IsNullOrEmpty(validationProblemDetails.Detail))
			{
				objectWriter.WriteString(new Utf8String("detail"), validationProblemDetails.Detail);
			}

			if (!String.IsNullOrEmpty(validationProblemDetails.Type))
			{
				objectWriter.WriteString(new Utf8String("type"), validationProblemDetails.Type);
			}

			if (!String.IsNullOrEmpty(validationProblemDetails.Instance))
			{
				objectWriter.WriteString(new Utf8String("instance"), validationProblemDetails.Instance);
			}

			if (validationProblemDetails.Status.HasValue)
			{
				objectWriter.WriteInteger(new Utf8String("status"), validationProblemDetails.Status.Value);
			}

			if (validationProblemDetails.Errors.Count > 0)
			{
				objectWriter.BeginObject("errors");
				
				foreach (KeyValuePair<string, string[]> error in validationProblemDetails.Errors)
				{
					objectWriter.BeginArray(error.Key, CbFieldType.String);

					foreach (string errorValue in error.Value)
					{
						objectWriter.WriteStringValue(errorValue);
					}
					
					objectWriter.EndArray();
				}
				
				objectWriter.EndObject();
			}

			objectWriter.EndObject();

			return objectWriter.ToObject();
		}
	}
}
