// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "dnactests/Defs.h"

#include "dnacalib/types/Joint.h"

namespace dnac2 {

namespace {

class JointTest : public ::testing::Test {
protected:
    void SetUp() override {
        a.setRotation({dnac2::rad{dnac2::deg{1.0f}}, dnac2::rad{dnac2::deg{5.0f}}, dnac2::rad{dnac2::deg{0.0f}}});
        a.setTranslation({3.0f, 1.0f, 2.0f});
        b.setRotation({dnac2::rad{dnac2::deg{1.0f}}, dnac2::rad{dnac2::deg{5.0f}}, dnac2::rad{dnac2::deg{0.0f}}});
        b.setTranslation({3.0f, 1.0f, 2.0f});
        c.setRotation({dnac2::rad{dnac2::deg{30.0f}}, dnac2::rad{dnac2::deg{-25.0f}}, dnac2::rad{dnac2::deg{60.0f}}});
        c.setTranslation({7.0f, 2.0f, -11.0f});
    }

    void TearDown() override {
    }

    pma::DefaultMemoryResource memRes;
    tdm::rot_seq rotSeq = tdm::rot_seq::xyz;
    tdm::rot_sign rotSigns = tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    dnac2::Joint a{rotSeq, rotSigns, &memRes};
    dnac2::Joint b{rotSeq, rotSigns, &memRes};
    dnac2::Joint c{rotSeq, rotSigns, &memRes};
};

using JointDeathTest = JointTest;

}  // namespace

TEST_F(JointDeathTest, SetParentInvalidDirect) {
    ASSERT_DEBUG_DEATH(a.setParent(&a, 0), "Assertion");
}

TEST_F(JointDeathTest, SetParentInvalidIndirect) {
    b.setParent(&a, 0);
    c.setParent(&b, 1);
    ASSERT_DEBUG_DEATH(a.setParent(&c, 2), "Assertion");
}

TEST_F(JointTest, ComputeLocalPose) {
    b.setParent(&a, 0);
    c.setParent(&b, 1);
    tdm::mat4<float> expectedLocalPose{0.996195f,
                                       0.0f,
                                       -0.087156f,
                                       0.0f,
                                       0.001521f,
                                       0.999848f,
                                       0.017386f,
                                       0.0f,
                                       0.087142f,
                                       -0.017452f,
                                       0.996043f,
                                       0.0f,
                                       3.0f,
                                       1.0f,
                                       2.0f,
                                       1.0f};
    tdm::mat4<float> expectedLocalPoseC{0.453154f,
                                        0.784886f,
                                        0.422618f,
                                        0.0f,
                                        -0.855655f,
                                        0.250014f,
                                        0.453154f,
                                        0.0f,
                                        0.250014f,
                                        -0.566964f,
                                        0.784886f,
                                        0.0f,
                                        7.0f,
                                        2.0f,
                                        -11.0f,
                                        1.0f};
    tdm::mat4<float> aLocalPose = a.getLocalPose();
    tdm::mat4<float> bLocalPose = b.getLocalPose();
    tdm::mat4<float> cLocalPose = c.getLocalPose();
    ASSERT_MAT_NEAR(aLocalPose, expectedLocalPose, 1e-5f);
    ASSERT_MAT_NEAR(bLocalPose, expectedLocalPose, 1e-5f);
    ASSERT_MAT_NEAR(cLocalPose, expectedLocalPoseC, 1e-5f);
}

TEST_F(JointTest, ComputeGlobalPose) {
    b.setParent(&a, 0);
    c.setParent(&b, 1);
    tdm::mat4<float> expectedGlobalPoseA{0.996195f,
                                         0.0f,
                                         -0.087156f,
                                         0.0f,
                                         0.001521f,
                                         0.999848f,
                                         0.017386f,
                                         0.0f,
                                         0.087142f,
                                         -0.017452f,
                                         0.996043f,
                                         0.0f,
                                         3.0f,
                                         1.0f,
                                         2.0f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseB{0.984809f,
                                         0.001521f,
                                         -0.173635f,
                                         0.0f,
                                         0.004551f,
                                         0.999392f,
                                         0.034568f,
                                         0.0f,
                                         0.173582f,
                                         -0.034833f,
                                         0.984203f,
                                         0.0f,
                                         6.16439f,
                                         1.964943f,
                                         3.748005f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseC{0.523201f,
                                         0.770377f,
                                         0.364391f,
                                         0.0f,
                                         -0.762859f,
                                         0.232775f,
                                         0.60321f,
                                         0.0f,
                                         0.379877f,
                                         -0.593579f,
                                         0.709477f,
                                         0.0f,
                                         11.157753f,
                                         4.357538f,
                                         -8.224539f,
                                         1.0f};

    tdm::mat4<float> aGlobalPose = a.getGlobalPose();
    tdm::mat4<float> bGlobalPose = b.getGlobalPose();
    tdm::mat4<float> cGlobalPose = c.getGlobalPose();
    ASSERT_MAT_NEAR(aGlobalPose, expectedGlobalPoseA, 1e-5f);
    ASSERT_MAT_NEAR(bGlobalPose, expectedGlobalPoseB, 1e-5f);
    ASSERT_MAT_NEAR(cGlobalPose, expectedGlobalPoseC, 1e-5f);
}

TEST_F(JointTest, ComputeGlobalPoseParentPoseChanged) {
    b.setParent(&a, 0);
    c.setParent(&a, 0);
    a.setRotation({dnac2::rad{dnac2::deg{1.0f}}, dnac2::rad{dnac2::deg{50.0f}}, dnac2::rad{dnac2::deg{0.0f}}});

    tdm::mat4<float> expectedGlobalPoseB{0.573587f,
                                         0.001521f,
                                         -0.819144f,
                                         0.0f,
                                         0.027661f,
                                         0.999392f,
                                         0.021225f,
                                         0.0f,
                                         0.818678f,
                                         -0.034833f,
                                         0.573196f,
                                         0.0f,
                                         6.473588f,
                                         1.964943f,
                                         0.998464f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseC{0.62547f,
                                         0.77739f,
                                         -0.066719f,
                                         0.0f,
                                         -0.199578f,
                                         0.242067f,
                                         0.949511f,
                                         0.0f,
                                         0.754291f,
                                         -0.580575f,
                                         0.306556f,
                                         0.0f,
                                         -0.898954f,
                                         3.191672f,
                                         -10.409462f,
                                         1.0f};
    tdm::mat4<float> bGlobalPose = b.getGlobalPose();
    tdm::mat4<float> cGlobalPose = c.getGlobalPose();
    ASSERT_MAT_NEAR(bGlobalPose, expectedGlobalPoseB, 1e-5f);
    ASSERT_MAT_NEAR(cGlobalPose, expectedGlobalPoseC, 1e-5f);
}

TEST_F(JointTest, ComputeGlobalPoseParentPoseChangedIndirect) {
    b.setParent(&a, 0);
    c.setParent(&b, 1);

    a.setRotation({dnac2::rad{dnac2::deg{1.0f}}, dnac2::rad{dnac2::deg{50.0f}}, dnac2::rad{dnac2::deg{0.0f}}});

    tdm::mat4<float> expectedGlobalPoseCAfterRotationChange{0.627622f,
                                                            0.770377f,
                                                            -0.112296f,
                                                            0.0f,
                                                            -0.112889f,
                                                            0.232775f,
                                                            0.965956f,
                                                            0.0f,
                                                            0.77029f,
                                                            -0.593579f,
                                                            0.233062f,
                                                            0.0f,
                                                            1.538562f,
                                                            4.357538f,
                                                            -10.998244f,
                                                            1.0f};
    tdm::mat4<float> cGlobalPose = c.getGlobalPose();
    ASSERT_MAT_NEAR(cGlobalPose, expectedGlobalPoseCAfterRotationChange, 1e-5f);

    a.setRotation({dnac2::rad{dnac2::deg{1.0f}}, dnac2::rad{dnac2::deg{5.0f}}, dnac2::rad{dnac2::deg{0.0f}}});
    a.setTranslation({3.0f, 1.0f, 5.0f});
    tdm::mat4<float> expectedGlobalPoseCAfterTranslationChange{0.523201f,
                                                               0.770377f,
                                                               0.364391f,
                                                               0.0f,
                                                               -0.762859f,
                                                               0.232775f,
                                                               0.60321f,
                                                               0.0f,
                                                               0.379877f,
                                                               -0.593579f,
                                                               0.709477f,
                                                               0.0f,
                                                               11.157753f,
                                                               4.357538f,
                                                               -5.224539f,
                                                               1.0f};
    cGlobalPose = c.getGlobalPose();
    ASSERT_MAT_NEAR(cGlobalPose, expectedGlobalPoseCAfterTranslationChange, 1e-5f);
}

TEST_F(JointTest, GetSkinningMatrix) {
    b.setParent(&a, 0);
    tdm::mat4<float> expectedBindPose{0.984809f,
                                      0.001521f,
                                      -0.173635f,
                                      0.0f,
                                      0.004551f,
                                      0.999392f,
                                      0.034568f,
                                      0.0f,
                                      0.173582f,
                                      -0.034833f,
                                      0.984203f,
                                      0.0f,
                                      6.16439f,
                                      1.964943f,
                                      3.748005f,
                                      1.0f};
    tdm::mat4<float> expectedSkinningMatrix{0.878779f,
                                            -0.112815f,
                                            -0.463703f,
                                            0.0f,
                                            0.393556f,
                                            0.720901f,
                                            0.570452f,
                                            0.0f,
                                            0.269929f,
                                            -0.683794f,
                                            0.677911f,
                                            0.0f,
                                            -1.037754f,
                                            3.806713f,
                                            2.944733f,
                                            1.0f};
    tdm::mat4<float> bindPose = b.getGlobalPose();
    ASSERT_MAT_NEAR(bindPose, expectedBindPose, 1e-5f);

    b.setBindPose(bindPose);
    b.setRotation({dnac2::rad{dnac2::deg{45.0f}}, dnac2::rad{dnac2::deg{30.0f}}, dnac2::rad{dnac2::deg{0.0f}}});
    tdm::mat4<float> skinningMatrix = b.getSkinningMatrix();

    ASSERT_MAT_NEAR(skinningMatrix, expectedSkinningMatrix, 1e-5f);
}

TEST_F(JointTest, CloneHierarchy) {
    /*
    create a more complex hierarchy:
    a
    + b
    | + e
    | + f
    |   | + h
    |   | + i
    + c
    | | + g
    |     | + j
    + d

    */
    dnac2::Joint d{rotSeq, rotSigns, &memRes};
    dnac2::Joint e{rotSeq, rotSigns, &memRes};
    dnac2::Joint f{rotSeq, rotSigns, &memRes};
    dnac2::Joint g{rotSeq, rotSigns, &memRes};
    dnac2::Joint h{rotSeq, rotSigns, &memRes};
    dnac2::Joint i{rotSeq, rotSigns, &memRes};
    dnac2::Joint j{rotSeq, rotSigns, &memRes};

    d.setRotation({dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}});
    d.setTranslation({2.0f, 0.0f, 4.0f});
    e.setRotation({dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}});
    e.setTranslation({2.0f, 5.0f, -3.0f});
    f.setRotation({dnac2::rad{dnac2::deg{-30.0f}}, dnac2::rad{dnac2::deg{45.0f}}, dnac2::rad{dnac2::deg{25.0f}}});
    f.setTranslation({2.0f, 0.0f, 2.0f});
    g.setRotation({dnac2::rad{dnac2::deg{-60.0f}}, dnac2::rad{dnac2::deg{90.0f}}, dnac2::rad{dnac2::deg{60.0f}}});
    g.setTranslation({3.0f, 1.0f, -5.0f});
    h.setRotation({dnac2::rad{dnac2::deg{45.0f}}, dnac2::rad{dnac2::deg{90.0f}}, dnac2::rad{dnac2::deg{-90.0f}}});
    h.setTranslation({3.0f, 0.0f, 0.0f});
    i.setRotation({dnac2::rad{dnac2::deg{60.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{30.0f}}});
    i.setTranslation({5.0f, 0.0f, 4.0f});
    j.setRotation({dnac2::rad{dnac2::deg{30.0f}}, dnac2::rad{dnac2::deg{-30.0f}}, dnac2::rad{dnac2::deg{8.0f}}});
    j.setTranslation({4.0f, 3.0f, 2.0f});

    b.setParent(&a, 0);
    c.setParent(&a, 0);
    d.setParent(&a, 0);

    e.setParent(&a, 1);
    f.setParent(&a, 1);

    g.setParent(&c, 2);

    h.setParent(&f, 5);
    i.setParent(&f, 5);

    j.setParent(&g, 6);

    tdm::mat4<float> expectedGlobalPoseA{0.996195f,
                                         0.0f,
                                         -0.087156f,
                                         0.0f,
                                         0.001521f,
                                         0.999848f,
                                         0.017386f,
                                         0.0f,
                                         0.087142f,
                                         -0.017452f,
                                         0.996043f,
                                         0.0f,
                                         3.0f,
                                         1.0f,
                                         2.0f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseB{0.984809f,
                                         0.001521f,
                                         -0.173635f,
                                         0.0f,
                                         0.004551f,
                                         0.999392f,
                                         0.034568f,
                                         0.0f,
                                         0.173582f,
                                         -0.034833f,
                                         0.984203f,
                                         0.0f,
                                         6.16439f,
                                         1.964943f,
                                         3.748005f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseC{0.489451f,
                                         0.77739f,
                                         0.395097f,
                                         0.0f,
                                         -0.812529f,
                                         0.242067f,
                                         0.530283f,
                                         0.0f,
                                         0.316597f,
                                         -0.580575f,
                                         0.750132f,
                                         0.0f,
                                         9.017838f,
                                         3.191672f,
                                         -9.531791f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseD{0.996195f,
                                         0.0f,
                                         -0.087156f,
                                         0.0f,
                                         0.001521f,
                                         0.999848f,
                                         0.017386f,
                                         0.0f,
                                         0.087142f,
                                         -0.017452f,
                                         0.996043f,
                                         0.0f,
                                         5.340959f,
                                         0.93019f,
                                         5.80986f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseE{0.984809f,
                                         0.001521f,
                                         -0.173635f,
                                         0.0f,
                                         0.004551f,
                                         0.999392f,
                                         0.034568f,
                                         0.0f,
                                         0.173582f,
                                         -0.034833f,
                                         0.984203f,
                                         0.0f,
                                         7.636018f,
                                         7.069444f,
                                         0.620965f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseF{0.50974f,
                                         0.32426f,
                                         -0.796882f,
                                         0.0f,
                                         -0.734477f,
                                         0.646352f,
                                         -0.206814f,
                                         0.0f,
                                         0.448005f,
                                         0.690713f,
                                         0.567633f,
                                         0.0f,
                                         8.481172f,
                                         1.898319f,
                                         5.369141f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseG{-0.316597f,
                                         0.580575f,
                                         -0.750132f,
                                         0.0f,
                                         -0.017613f,
                                         -0.794273f,
                                         -0.607305f,
                                         0.0f,
                                         -0.948397f,
                                         -0.179059f,
                                         0.26169f,
                                         0.0f,
                                         8.090679f,
                                         8.668787f,
                                         -11.566879f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseH{-0.448005f,
                                         -0.690713f,
                                         -0.567633f,
                                         0.0f,
                                         0.879794f,
                                         -0.227754f,
                                         -0.417241f,
                                         0.0f,
                                         0.158913f,
                                         -0.686327f,
                                         0.70972f,
                                         0.0f,
                                         10.010392f,
                                         2.871099f,
                                         2.978496f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseI{0.074209f,
                                         0.603994f,
                                         -0.793527f,
                                         0.0f,
                                         -0.057489f,
                                         0.796989f,
                                         0.601252f,
                                         0.0f,
                                         0.995584f,
                                         0.001001f,
                                         0.093867f,
                                         0.0f,
                                         12.821892f,
                                         6.28247f,
                                         3.655266f,
                                         1.0f};
    tdm::mat4<float> expectedGlobalPoseJ{-0.747834f,
                                         0.312639f,
                                         -0.585664f,
                                         0.0f,
                                         -0.308622f,
                                         -0.944773f,
                                         -0.110259f,
                                         0.0f,
                                         -0.58779f,
                                         0.098294f,
                                         0.80302f,
                                         0.0f,
                                         4.874661f,
                                         8.250151f,
                                         -15.865945f,
                                         1.0f};

    dnac2::Vector<dnac2::Joint> output{10, dnac2::Joint{rotSeq, rotSigns, &memRes}, &memRes};
    dnac2::Vector<dnac2::Joint> original{a, b, c, d, e, f, g, h, i, j};
    dnac2::JointHierarchy::clone(original, {output.data(), output.size()}, &memRes);

    ASSERT_MAT_NEAR(output[0].getGlobalPose(), expectedGlobalPoseA, 1e-5f);
    ASSERT_MAT_NEAR(output[1].getGlobalPose(), expectedGlobalPoseB, 1e-5f);
    ASSERT_MAT_NEAR(output[2].getGlobalPose(), expectedGlobalPoseC, 1e-5f);
    ASSERT_MAT_NEAR(output[3].getGlobalPose(), expectedGlobalPoseD, 1e-5f);
    ASSERT_MAT_NEAR(output[4].getGlobalPose(), expectedGlobalPoseE, 1e-5f);
    ASSERT_MAT_NEAR(output[5].getGlobalPose(), expectedGlobalPoseF, 1e-5f);
    ASSERT_MAT_NEAR(output[6].getGlobalPose(), expectedGlobalPoseG, 1e-5f);
    ASSERT_MAT_NEAR(output[7].getGlobalPose(), expectedGlobalPoseH, 1e-5f);
    ASSERT_MAT_NEAR(output[8].getGlobalPose(), expectedGlobalPoseI, 1e-5f);
    ASSERT_MAT_NEAR(output[9].getGlobalPose(), expectedGlobalPoseJ, 1e-5f);
}

TEST_F(JointTest, Orient) {
    dnac2::Joint d{nullptr,
                   0,
                   {0.0f, 107.864f, 3.166f},
                   {dnac2::rad{dnac2::deg{-90.0f}}, dnac2::rad{dnac2::deg{12.357f}}, dnac2::rad{dnac2::deg{89.999f}}},
                   rotSeq,
                   rotSigns,
                   &memRes};
    dnac2::Joint e{&d,
                   0,
                   {15.038f, 0.0f, 0.0f},
                   {dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{-1.533f}}},
                   rotSeq,
                   rotSigns,
                   &memRes};
    dnac2::Joint f{&e,
                   1,
                   {10.624f, 0.0f, 0.0f},
                   {dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{-23.154f}}},
                   rotSeq,
                   rotSigns,
                   &memRes};
    dnac2::Joint g{&f,
                   2,
                   {5.317f, 0.0f, 0.0f},
                   {dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.905f}}},
                   rotSeq,
                   rotSigns,
                   &memRes};
    dnac2::Joint h{&g,
                   3,
                   {5.28f, 0.0f, 0.0f},
                   {dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{11.426f}}},
                   rotSeq,
                   rotSigns,
                   &memRes};

    const dnac2::fmat4 expectedLocalD = {1.7048954889409274e-05f,
                                         0.9768331601756076f,
                                         -0.21400228244266228f,
                                         0.0f,
                                         -3.7350444352934895e-06f,
                                         -0.2140022824100678f,
                                         -0.9768331603243878f,
                                         0.0f,
                                         -0.9999999998476914f,
                                         1.745329251917616e-05f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         107.864f,
                                         3.166f,
                                         1.0f};

    const dnac2::fmat4 expectedLocalE = {0.9996420823291566f,
                                         -0.026752705220734925f,
                                         0.0f,
                                         0.0f,
                                         0.026752705220734925f,
                                         0.9996420823291566f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         1.0f,
                                         0.0f,
                                         15.038f,
                                         0.0f,
                                         0.0f,
                                         1.0f};

    const dnac2::fmat4 expectedLocalF = {0.9194513198331908f,
                                         -0.3932038535632673f,
                                         0.0f,
                                         0.0f,
                                         0.3932038535632673f,
                                         0.9194513198331908f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         1.0f,
                                         0.0f,
                                         10.624f,
                                         0.0f,
                                         0.0f,
                                         1.0f};

    const dnac2::fmat4 expectedLocalG = {0.9998752579523956f,
                                         0.015794572948653687f,
                                         0.0f,
                                         0.0f,
                                         -0.015794572948653687f,
                                         0.9998752579523956f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         1.0f,
                                         0.0f,
                                         5.317f,
                                         0.0f,
                                         0.0f,
                                         1.0f};

    const dnac2::fmat4 expectedLocalH = {0.9801813796395183f,
                                         0.19810215296147207f,
                                         0.0f,
                                         0.0f,
                                         -0.19810215296147207f,
                                         0.9801813796395183f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         0.0f,
                                         1.0f,
                                         0.0f,
                                         5.28f,
                                         0.0f,
                                         1.2836953722228372e-16f,
                                         1.0f};

    ASSERT_MAT_NEAR(d.getLocalPose(), expectedLocalD, 1e-5f);
    ASSERT_MAT_NEAR(e.getLocalPose(), expectedLocalE, 1e-5f);
    ASSERT_MAT_NEAR(f.getLocalPose(), expectedLocalF, 1e-5f);
    ASSERT_MAT_NEAR(g.getLocalPose(), expectedLocalG, 1e-5f);
    ASSERT_MAT_NEAR(h.getLocalPose(), expectedLocalH, 1e-5f);
}

}  // namespace dnac2
