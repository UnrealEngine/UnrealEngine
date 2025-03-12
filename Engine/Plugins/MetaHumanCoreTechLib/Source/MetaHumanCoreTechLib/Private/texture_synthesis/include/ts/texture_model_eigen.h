// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <carbon/io/JsonIO.h>
#include <carbon/utils/TaskThreadPool.h>
#include <carbon/Math.h>

#include <ts/pca_eigen.h>
#include <ts/sl_model_eigen.h>
#include <ts/model_data_provider_interface.h>

#include <string>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE::ts)

struct TextureModelParamsEigen
{
    int resolution;
    int resolution_LF;
    int n_characters;
    float lpf_sigma;
    int downsampling_method;
    int upsampling_method;
    int n_chr_albedos;
    int n_chr_normals;
    std::string cs;
    std::string sl_model_type;
    int v_ui_axis_transform;

    TextureModelParamsEigen(const TITAN_NAMESPACE::JsonElement& j);
    TextureModelParamsEigen() {}

};

class TextureModelEigen
{
public:
    using Scalar = SLModelEigen::Scalar;
    using Vector2 = SLModelEigen::Vector2;
    using Vector3 = SLModelEigen::Vector3;
    using VectorX = SLModelEigen::VectorX;
    using MatrixType = SLModelEigen::MatrixType;
    using ImageType = SLModelEigen::ImageType;

public:
    TextureModelEigen() = delete;
    explicit TextureModelEigen(const TextureModelParamsEigen& params);

    // load the required data and initialize the texture model
    bool Load(IModel_Data_Provider* modelDataProvider);

    //! validates the model data
    bool IsValid() const;

    int Rows() const { return m_params.resolution; }
    int Cols() const { return m_params.resolution; }

    bool SynthesizeAlbedo(Eigen::Vector4<uint8_t>* outData, const Vector2& vui, const int HFchrIndex, const int mapId, TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const;
    bool SynthesizeNormal(Eigen::Vector4<uint8_t>* outData, const Vector2& vui, const int HFchrIndex, const int mapId, TITAN_NAMESPACE::TaskThreadPool* taskThreadPool) const;

    Vector3 SkinTone(const Vector2& v) const { return m_slModel.SkinTone(v); }

    Vector2 VuiToV(const Vector2& vui) const;

    Vector2 ApplyAxisTransform(const Vector2& vui, int vuiAxisTransform) const;

private:
    TextureModelParamsEigen m_params;
    SLModelEigen m_slModel;
    IModel_Data_Provider* m_modelDataProvider;
    MatrixType m_vToVuiMap;
    ImageType m_uvMask3;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE::ts)
