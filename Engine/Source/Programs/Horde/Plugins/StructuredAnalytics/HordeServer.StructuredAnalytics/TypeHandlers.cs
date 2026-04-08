// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data;
using Dapper;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Streams;

namespace HordeServer.Analytics
{
	/// <summary>
	/// Type handler helpers.
	/// </summary>
	public static class TypeHandlers
	{
		/// <summary>
		/// Registers type handlers.
		/// </summary>
		public static void RegisterTypeHandlers()
		{
			SqlMapper.AddTypeHandler(new StreamIdHandler());
			SqlMapper.AddTypeHandler(new TemplateIdHandler());
			SqlMapper.AddTypeHandler(new JobIdHandler());
			SqlMapper.AddTypeHandler(new JobStepIdHandler());
		}
	}
	/// <summary>
	/// Type handler for <see cref="StreamId"/>.
	/// </summary>
	public class StreamIdHandler : SqlMapper.TypeHandler<StreamId>
	{
		/// <inheritdoc/>
		public override void SetValue(IDbDataParameter parameter, StreamId value) => parameter.Value = value.Id.ToString();

		/// <inheritdoc/>
		public override StreamId Parse(object value) => value != null && !String.IsNullOrEmpty(value.ToString()) && value != DBNull.Value ? new StreamId(value.ToString()!) : new StreamId(String.Empty);
	}

	/// <summary>
	/// Type handler for <see cref="TemplateId"/>.
	/// </summary>
	public class TemplateIdHandler : SqlMapper.TypeHandler<TemplateId>
	{
		/// <inheritdoc/>
		public override void SetValue(IDbDataParameter parameter, TemplateId value)
			=> parameter.Value = value.Id.ToString();

		/// <inheritdoc/>
		public override TemplateId Parse(object value) => value != null && !String.IsNullOrEmpty(value.ToString()) && value != DBNull.Value ? new TemplateId(value.ToString()!) : new TemplateId(String.Empty);
	}

	/// <summary>
	/// Type handler for <see cref="JobId"/>.
	/// </summary>
	public class JobIdHandler : SqlMapper.TypeHandler<JobId>
	{
		/// <inheritdoc/>
		public override void SetValue(IDbDataParameter parameter, JobId value) => parameter.Value = value.Id.ToString();

		/// <inheritdoc/>
		public override JobId Parse(object value) => value != null && !String.IsNullOrEmpty(value.ToString()) && value != DBNull.Value ? new JobId(BinaryId.Parse(value.ToString()!)) : JobId.Empty;
	}

	/// <summary>
	/// Type handler for <see cref="JobStepId"/>.
	/// </summary>
	public class JobStepIdHandler : SqlMapper.TypeHandler<JobStepId>
	{
		/// <inheritdoc/>
		public override void SetValue(IDbDataParameter parameter, JobStepId value) => parameter.Value = value.Id.ToString();

		/// <inheritdoc/>
		public override JobStepId Parse(object value) => value != null && !String.IsNullOrEmpty(value.ToString()) && value != DBNull.Value ? JobStepId.Parse(value.ToString()!) : new JobStepId(0);
	}
}