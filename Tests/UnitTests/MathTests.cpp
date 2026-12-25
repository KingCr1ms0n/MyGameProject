#include <gtest/gtest.h>

#include <cmath>

#include "Core/Math/Matrix4x4.h"
#include "Core/Math/Vector2.h"
#include "Core/Math/Vector3.h"
#include "Core/Math/Vector4.h"

namespace
{

using namespace Aether::Math;

void ExpectMatrixNear(const Matrix4x4& a, const Matrix4x4& b, float epsilon = 1e-4f)
{
    for (uint32_t i = 0; i < 16; ++i)
    {
        EXPECT_NEAR(a[i], b[i], epsilon) << "element " << i;
    }
}

TEST(MathTests, VectorOperations)
{
    const Vector3 a{ 1.0f, 2.0f, 3.0f };
    const Vector3 b{ 4.0f, 5.0f, 6.0f };
    EXPECT_FLOAT_EQ(a.Dot(b), 32.0f);
    const Vector3 cross = a.Cross(b);
    EXPECT_FLOAT_EQ(cross.X, -3.0f);
    EXPECT_FLOAT_EQ(cross.Y, 6.0f);
    EXPECT_FLOAT_EQ(cross.Z, -3.0f);
    EXPECT_NEAR((Vector3{ 3.0f, 4.0f, 0.0f }).Length(), 5.0f, 1e-6f);
    EXPECT_NEAR(a.Normalize().Length(), 1.0f, 1e-6f);
    EXPECT_FLOAT_EQ((Vector2{ 3.0f, 4.0f }).Dot(Vector2{ 2.0f, -1.0f }), 2.0f);
}

TEST(MathTests, RowVectorTransformAndComposition)
{
    const Matrix4x4 translation = Matrix4x4::Translation(10.0f, 20.0f, 30.0f);
    const Vector3 point{ 1.0f, 2.0f, 3.0f };
    const Vector3 moved = translation.TransformPoint(point);
    EXPECT_FLOAT_EQ(moved.X, 11.0f);
    EXPECT_FLOAT_EQ(moved.Y, 22.0f);
    EXPECT_FLOAT_EQ(moved.Z, 33.0f);
    EXPECT_FLOAT_EQ(translation.TransformDirection(Vector3::UnitX()).X, 1.0f);

    // Row-vector composition applies the left matrix first.
    const Matrix4x4 scale = Matrix4x4::Scaling(2.0f, 2.0f, 2.0f);
    const Matrix4x4 composed = scale * translation;
    const Vector3 result = composed.TransformPoint(point);
    EXPECT_FLOAT_EQ(result.X, 12.0f);
    EXPECT_FLOAT_EQ(result.Y, 24.0f);
    EXPECT_FLOAT_EQ(result.Z, 36.0f);
}

TEST(MathTests, RotationLeftHanded)
{
    const Vector3 unitZ = Vector3::UnitZ();
    const Vector3 rotated = unitZ * Matrix4x4::RotationY(kHalfPi);
    EXPECT_NEAR(rotated.X, 1.0f, 1e-5f);
    EXPECT_NEAR(rotated.Y, 0.0f, 1e-5f);
    EXPECT_NEAR(rotated.Z, 0.0f, 1e-5f);
}

TEST(MathTests, PerspectiveLHAndLookAtLH)
{
    const Matrix4x4 proj = Matrix4x4::PerspectiveLH(kHalfPi, 1.0f, 1.0f, 100.0f);
    const Vector4 nearClip = Vector4(0.0f, 0.0f, 1.0f, 1.0f) * proj;
    EXPECT_NEAR(nearClip.Z, 0.0f, 1e-5f);
    EXPECT_NEAR(nearClip.W, 1.0f, 1e-5f);
    const Vector4 farClip = Vector4(0.0f, 0.0f, 100.0f, 1.0f) * proj;
    EXPECT_NEAR(farClip.Z, 100.0f, 1e-3f);
    EXPECT_NEAR(farClip.W, 100.0f, 1e-5f);

    const Vector3 eye{ 0.0f, 0.0f, -5.0f };
    const Matrix4x4 view = Matrix4x4::LookAtLH(eye, Vector3::Zero(), Vector3::UnitY());
    const Vector3 originInView = view.TransformPoint(Vector3::Zero());
    EXPECT_NEAR(originInView.X, 0.0f, 1e-5f);
    EXPECT_NEAR(originInView.Y, 0.0f, 1e-5f);
    EXPECT_NEAR(originInView.Z, 5.0f, 1e-5f);
    EXPECT_NEAR(eye.X, -view.At(3, 0), 1e-5f);
}

TEST(MathTests, OrthographicLHMapsBoundsToUnitDepth)
{
    const Matrix4x4 proj = Matrix4x4::OrthographicLH(10.0f, 8.0f, 1.0f, 21.0f);
    const Vector4 bottomLeftNear = Vector4(-5.0f, -4.0f, 1.0f, 1.0f) * proj;
    EXPECT_NEAR(bottomLeftNear.X, -1.0f, 1e-5f);
    EXPECT_NEAR(bottomLeftNear.Y, -1.0f, 1e-5f);
    EXPECT_NEAR(bottomLeftNear.Z, 0.0f, 1e-5f);
    EXPECT_NEAR(bottomLeftNear.W, 1.0f, 1e-5f);

    const Vector4 topRightFar = Vector4(5.0f, 4.0f, 21.0f, 1.0f) * proj;
    EXPECT_NEAR(topRightFar.X, 1.0f, 1e-5f);
    EXPECT_NEAR(topRightFar.Y, 1.0f, 1e-5f);
    EXPECT_NEAR(topRightFar.Z, 1.0f, 1e-5f);
    EXPECT_NEAR(topRightFar.W, 1.0f, 1e-5f);
}

TEST(MathTests, InvertAndNormalMatrixUnderNonUniformScale)
{
    const Matrix4x4 model =
        Matrix4x4::Scaling(2.0f, 1.0f, 1.0f) *
        Matrix4x4::RotationY(0.5f) *
        Matrix4x4::Translation(3.0f, -2.0f, 4.0f);
    ExpectMatrixNear(model * model.Invert(), Matrix4x4::Identity(), 1e-4f);

    const Matrix4x4 scaleOnly = Matrix4x4::Scaling(2.0f, 1.0f, 1.0f);
    const Vector3 normal = Vector3{ 1.0f, 1.0f, 0.0f }.Normalize();
    const Vector3 transformedNormal =
        scaleOnly.NormalMatrix().TransformDirection(normal).Normalize();
    // Inverse-transpose of scale(2,1,1) halves the X component: (0.4472, 0.8944, 0).
    EXPECT_NEAR(transformedNormal.X, 0.5f * transformedNormal.Y, 1e-5f);
    EXPECT_NEAR(transformedNormal.Z, 0.0f, 1e-5f);
    EXPECT_NEAR(transformedNormal.Length(), 1.0f, 1e-5f);
    // Adding rotation (an orthonormal factor) does not change the length.
    EXPECT_NEAR(model.NormalMatrix().TransformDirection(normal).Length(),
        0.790569f, 1e-4f);

    ExpectMatrixNear(Matrix4x4::Scaling(0.0f, 1.0f, 1.0f).Invert(), Matrix4x4::Identity());
}

} // namespace
