// Copyright Epic Games, Inc. All Rights Reserved.

using DatasmithRhino.ExportContext;
using DatasmithRhino.Utils;
using Rhino.DocObjects;
using System.Collections.Generic;
using System.Drawing;
using System;
using Rhino;
using Rhino.Geometry;

namespace DatasmithRhino.ElementExporters
{
	public class DatasmithRhinoMaterialExporter : IDatasmithRhinoElementExporter<DatasmithRhinoMaterialExporter, DatasmithMaterialInfo>
	{
		///// BEGIN IDatasmithRhinoElementExporter Interface /////

		protected override int GetElementsToSynchronizeCount()
		{
			return ExportContext.MaterialHashToMaterialInfo.Count;
		}

		protected override IEnumerable<DatasmithMaterialInfo> GetElementsToSynchronize()
		{
			return ExportContext.MaterialHashToMaterialInfo.Values;
		}

		protected override FDatasmithFacadeElement CreateElement(DatasmithMaterialInfo ElementInfo)
		{
			FDatasmithFacadeUEPbrMaterial DatasmithMaterial = new FDatasmithFacadeUEPbrMaterial(ElementInfo.Name);
			DatasmithMaterial.SetLabel(ElementInfo.UniqueLabel);

			ParseMaterial(DatasmithMaterial, ElementInfo.RhinoMaterial);

			return DatasmithMaterial;
		}

		protected override void AddElement(DatasmithMaterialInfo ElementInfo)
		{
			DatasmithScene.AddMaterial(ElementInfo.ExportedMaterial);
		}

		protected override void ModifyElement(DatasmithMaterialInfo ElementInfo)
		{
			// There is currently no way to edit the material graph of a UEPbrMaterial,
			// That means we must replace the existing material with a new material instead of updating it.
			DeleteElement(ElementInfo);
			ElementInfo.SetExportedElement(CreateElement(ElementInfo));
			AddElement(ElementInfo);
		}

		protected override void DeleteElement(DatasmithMaterialInfo ElementInfo)
		{
			DatasmithScene.RemoveMaterial(ElementInfo.ExportedMaterial);
		}

		///// END IDatasmithRhinoElementExporter Interface /////

		private void ParseMaterial(FDatasmithFacadeUEPbrMaterial DSMaterial, Material RhinoMaterial)
		{
			Color MaterialDiffuseColor = RhinoMaterial.DiffuseColor;
			MaterialDiffuseColor = Color.FromArgb(255 - (byte)(255 * RhinoMaterial.Transparency), MaterialDiffuseColor);
			float Roughness = 1f - (float) (RhinoMaterial.Shine / Material.MaxShine);
			float Reflectivity = (float) RhinoMaterial.Reflectivity;
			
			#if RHINO_VERSION_8_OR_NEWER
			// Rhino Materials have different shading models and properties need to be adjusted based on that
			if (RhinoMaterial.IsPhysicallyBased)
			{
				MaterialDiffuseColor = RhinoMaterial.PhysicallyBased.BaseColor.AsSystemColor();
				Roughness = (float)RhinoMaterial.PhysicallyBased.Roughness;
				Reflectivity = (float)RhinoMaterial.PhysicallyBased.Metallic;
			}
			#endif
			
			Texture[] MaterialTextures = RhinoMaterial.GetTextures();
			for (int TextureIndex = 0; TextureIndex < MaterialTextures.Length; ++TextureIndex)
			{
				Texture RhinoTexture = MaterialTextures[TextureIndex];
				if(RhinoTexture != null)
				{
					DatasmithTextureInfo TextureInfo = ExportContext.GetTextureInfoFromRhinoTexture(RhinoTexture.Id);
					if (TextureInfo != null)
					{
						AddTextureToMaterial(DSMaterial, TextureInfo, MaterialDiffuseColor);
					}
				}
			}

			// Set a diffuse color if there's nothing in the BaseColor
			if (DSMaterial.GetBaseColor().GetExpression() == null)
			{
				FDatasmithFacadeMaterialExpressionColor ColorExpression = DSMaterial.AddMaterialExpressionColor();
				ColorExpression.SetName("Diffuse Color");
				ColorExpression.SetsRGBColor(MaterialDiffuseColor.R, MaterialDiffuseColor.G, MaterialDiffuseColor.B, MaterialDiffuseColor.A);
				ColorExpression.ConnectExpression(DSMaterial.GetBaseColor());
			}

			if (RhinoMaterial.Transparency > 0)
			{
				DSMaterial.SetBlendMode(/*EBlendMode::BLEND_Translucent*/2);
				if (DSMaterial.GetOpacity().GetExpression() == null)
				{
					// Transparent color
					FDatasmithFacadeMaterialExpressionScalar Scalar = DSMaterial.AddMaterialExpressionScalar();
					Scalar.SetName("Opacity");
					Scalar.SetScalar(1 - (float)RhinoMaterial.Transparency);
					Scalar.ConnectExpression(DSMaterial.GetOpacity());
				}
				else
				{
					// Modulate the opacity map with the color transparency setting
					FDatasmithFacadeMaterialExpressionGeneric Multiply = DSMaterial.AddMaterialExpressionGeneric();
					Multiply.SetExpressionName("Multiply");

					FDatasmithFacadeMaterialExpressionScalar Scalar = DSMaterial.AddMaterialExpressionScalar();
					Scalar.SetName("Opacity Output Level");
					Scalar.SetScalar(1 - (float)RhinoMaterial.Transparency);
					Scalar.ConnectExpression(Multiply.GetInput(0));

					FDatasmithFacadeMaterialExpression CurrentOpacityExpression = DSMaterial.GetOpacity().GetExpression();
					CurrentOpacityExpression.ConnectExpression(Multiply.GetInput(1));

					DSMaterial.GetOpacity().SetExpression(Multiply);
				}
			}
			
			FDatasmithFacadeMaterialExpressionScalar ShininessExpression = DSMaterial.AddMaterialExpressionScalar();
			ShininessExpression.SetName("Roughness");
			ShininessExpression.SetScalar(Roughness);
			ShininessExpression.ConnectExpression(DSMaterial.GetRoughness());
			
			FDatasmithFacadeMaterialExpressionScalar ReflectivityExpression = DSMaterial.AddMaterialExpressionScalar();
			ReflectivityExpression.SetName("Metallic");
			ReflectivityExpression.SetScalar(Reflectivity);
			ReflectivityExpression.ConnectExpression(DSMaterial.GetMetallic());
		}

		private static void AddTextureToMaterial(FDatasmithFacadeUEPbrMaterial DSMaterial, DatasmithTextureInfo TextureInfo, Color DiffuseColor)
		{
			if (!TextureInfo.IsSupported())
			{
				return;
			}

			Texture RhinoTexture = TextureInfo.RhinoTexture;

			// Extract texture mapping info
			double BlendConstant, BlendA0, BlendA1, BlendA2, BlendA3;
			RhinoTexture.GetAlphaBlendValues(out BlendConstant, out BlendA0, out BlendA1, out BlendA2, out BlendA3);
			FDatasmithFacadeMaterialsUtils.FWeightedMaterialExpressionParameters WeightedExpressionParameters = new FDatasmithFacadeMaterialsUtils.FWeightedMaterialExpressionParameters((float)BlendConstant);
			FDatasmithFacadeMaterialsUtils.FUVEditParameters UVParameters = GetUVParameter(RhinoTexture);

			switch (RhinoTexture.TextureType)
			{
				case TextureType.Bitmap:
					{
						FDatasmithFacadeMaterialExpression TextureExpression = FDatasmithFacadeMaterialsUtils.CreateTextureExpression(DSMaterial, "Diffuse Map", TextureInfo.Name, UVParameters);

						WeightedExpressionParameters.SetColorsRGB(DiffuseColor.R, DiffuseColor.G, DiffuseColor.B, DiffuseColor.A);
						WeightedExpressionParameters.SetExpression(TextureExpression);
						FDatasmithFacadeMaterialExpression Expression = FDatasmithFacadeMaterialsUtils.CreateWeightedMaterialExpression(DSMaterial, "Diffuse Color", WeightedExpressionParameters);

						DSMaterial.GetBaseColor().SetExpression(Expression);
					}
					break;
				case TextureType.Bump:
					{
						FDatasmithFacadeMaterialExpression TextureExpression = FDatasmithFacadeMaterialsUtils.CreateTextureExpression(DSMaterial, "Bump Map", TextureInfo.Name, UVParameters);

						WeightedExpressionParameters.SetExpression(TextureExpression);
						WeightedExpressionParameters.SetTextureMode(FDatasmithFacadeTexture.ETextureMode.Bump);
						FDatasmithFacadeMaterialExpression Expression = FDatasmithFacadeMaterialsUtils.CreateWeightedMaterialExpression(DSMaterial, "Bump Height", WeightedExpressionParameters);

						DSMaterial.GetNormal().SetExpression(Expression);
					}
					break;
				case TextureType.Transparency:
					{
						FDatasmithFacadeMaterialExpression TextureExpression = FDatasmithFacadeMaterialsUtils.CreateTextureExpression(DSMaterial, "Opacity Map", TextureInfo.Name, UVParameters);

						Color BlendColor = Color.White;
						WeightedExpressionParameters.SetColorsRGB(BlendColor.R, BlendColor.G, BlendColor.B, BlendColor.A);
						WeightedExpressionParameters.SetExpression(TextureExpression);
						FDatasmithFacadeMaterialExpression Expression = FDatasmithFacadeMaterialsUtils.CreateWeightedMaterialExpression(DSMaterial, "White", WeightedExpressionParameters);

						DSMaterial.GetOpacity().SetExpression(Expression);
						if (Math.Abs(BlendConstant) > float.Epsilon)
						{
							DSMaterial.SetBlendMode(/*EBlendMode::BLEND_Translucent*/2);
						}
					}
					break;
			}

			
			// Sadly this can't be done in GetUVParameter() since the Expression is not exposed in FUVEditParameters
			// Replace this if FUVEditParameters.SetTilingPivot() is implemented in Datasmith Facade
			FDatasmithFacadeMaterialExpressionColor TilingPivotExpression = DatasmithRhinoUtilities.GetMaterialExpressionByName("Tiling_Pivot", DSMaterial) as FDatasmithFacadeMaterialExpressionColor;
			// Tiling Pivot for Textures need to be adjusted to (0, 1) so it matches Rhino Textures
			TilingPivotExpression?.SetColor(0, 1, 0, 1);
		}

		/// <summary>
		/// Returns the UV Parameters for the given Texture.
		/// If the texture uses a non-surface projection in Rhino, it'll be applied like if it was a surface projection instead
		/// since it's the way it's used in DataSmith and log a warning (warning only available from Version 8+)
		/// </summary>
		/// <param name="RhinoTexture"></param>
		/// <returns></returns>
		private static FDatasmithFacadeMaterialsUtils.FUVEditParameters GetUVParameter(Texture RhinoTexture)
		{
			// Extract texture mapping info
			FDatasmithFacadeMaterialsUtils.FUVEditParameters UVParameters = new FDatasmithFacadeMaterialsUtils.FUVEditParameters();

			// Use cached texture coordinates(channel 0)
			UVParameters.SetChannelIndex(0);

			float RepeatX;
			float RepeatY;
			float Degrees;
			float OffsetX;
			float OffsetY;

			// These two implementations are equivalent, however from Rhino8 and above, the API implemented
			// some new ways to gather UV transformation data that is said to be recommended and more precise
			// hence this separation so it supports a proper implementation in newer versions
			#if RHINO_VERSION_8_OR_NEWER
			{
				// this check is only available in 8+
				if(RhinoTexture.ProjectionMode != TextureProjectionModes.MappingChannel)
					RhinoApp.WriteLine($"Warning. Texture projection mode <{RhinoTexture.ProjectionMode}> is not supported in texture: <{RhinoTexture.FileName}>.");
				
				RhinoTexture.UvwTransform.DecomposeTextureMapping(out Vector3d Offset, out Vector3d Repeat, out Vector3d Rotation);
				RepeatX = (float)Repeat.X;
				RepeatY = (float)Repeat.Y;
				float RotationRadians = - (float) Rotation.Z; 
				Degrees = RotationRadians * (float)( 180.0f / Math.PI);
				float UserOffsetU = (float) - Offset.X;
				float UserOffsetV = (float) Offset.Y;

				float Cos = (float)Math.Cos(RotationRadians);
				float Sin = (float)Math.Sin(RotationRadians);
				OffsetX = Cos * UserOffsetU - Sin * UserOffsetV;
				OffsetY = Sin * UserOffsetU + Cos * UserOffsetV;
			}
			#else
			{
				float a = (float) RhinoTexture.UvwTransform[0, 0]; 
				float b = (float) RhinoTexture.UvwTransform[0, 1];
				float c = (float) RhinoTexture.UvwTransform[1, 0]; 
				float d = (float) RhinoTexture.UvwTransform[1, 1]; 
				float tx = (float) RhinoTexture.UvwTransform[0, 3];
				float ty = (float) RhinoTexture.UvwTransform[1, 3];
			
				RepeatX = (float) Math.Sqrt( (a * a) + (b * b));
				RepeatY = (float) Math.Sqrt( (c * c) + (d * d));
				float Radians =  (float) Math.Atan2(b, a);
				Degrees = (float) (Radians * 180 / Math.PI);

				OffsetX = tx / RepeatX;
				OffsetY = - ty / RepeatY;
			}
			#endif
			
			UVParameters.SetUVTiling(RepeatX, RepeatY);
			UVParameters.SetRotationAngle(Degrees);
			UVParameters.SetUVOffset(OffsetX, OffsetY);
			
			// Rotation Pivot for Textures need to be adjusted to (0, 1) so it matches Rhino Textures
			UVParameters.SetRotationPivot(0, 1, 0);
			
			return UVParameters;
		}
	}
}