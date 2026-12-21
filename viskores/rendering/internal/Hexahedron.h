//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================
#pragma once

#include <viskores/Math.h>
#include <viskores/VectorAnalysis.h>
#include <limits>

namespace viskores
{
namespace rendering
{
namespace internal
{
namespace hex
{
VISKORES_EXEC_CONT inline int FaceCorner(int face, int corner)
{
  const int faces[6][4] = { { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 3, 7, 6, 2 },
                            { 0, 4, 7, 3 }, { 0, 3, 2, 1 }, { 4, 5, 6, 7 } };
  return faces[face][corner];
}
template <typename T>
VISKORES_EXEC_CONT void Evaluate(const viskores::Vec<viskores::Vec<T, 3>, 8>& points,
                                 const viskores::Vec<T, 3>& pc,
                                 viskores::Vec<T, 3>& relative,
                                 viskores::Vec<T, 3> jacobian[3])
{
  const int corners[8][3] = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 },
                              { 0, 0, 1 }, { 1, 0, 1 }, { 1, 1, 1 }, { 0, 1, 1 } };
  relative = viskores::Vec<T, 3>(T(0));
  for (int c = 0; c < 3; ++c)
    jacobian[c] = viskores::Vec<T, 3>(T(0));
  for (int v = 0; v < 8; ++v)
  {
    T weight[3], sign[3];
    for (int c = 0; c < 3; ++c)
    {
      sign[c] = corners[v][c] ? T(1) : T(-1);
      weight[c] = corners[v][c] ? pc[c] : T(1) - pc[c];
    }
    const auto offset = points[v] - points[0];
    relative += offset * (weight[0] * weight[1] * weight[2]);
    for (int c = 0; c < 3; ++c)
      jacobian[c] += offset * (sign[c] * weight[(c + 1) % 3] * weight[(c + 2) % 3]);
  }
}
template <typename T>
VISKORES_EXEC_CONT bool Solve(const viskores::Vec<T, 3> j[3],
                              const viskores::Vec<T, 3>& rhs,
                              viskores::Vec<T, 3>& result)
{
  const T determinant = viskores::Dot(j[0], viskores::Cross(j[1], j[2]));
  if (!viskores::IsFinite(determinant) || determinant == T(0))
    return false;
  result = { viskores::Dot(rhs, viskores::Cross(j[1], j[2])) / determinant,
             viskores::Dot(j[0], viskores::Cross(rhs, j[2])) / determinant,
             viskores::Dot(j[0], viskores::Cross(j[1], rhs)) / determinant };
  return viskores::IsFinite(result[0]) && viskores::IsFinite(result[1]) &&
    viskores::IsFinite(result[2]);
}
template <typename T>
VISKORES_EXEC_CONT bool Coordinates(const viskores::Vec<viskores::Vec<T, 3>, 8>& points,
                                    const viskores::Vec<T, 3>& location,
                                    viskores::Vec<T, 3>& pc)
{
  pc = viskores::Vec<T, 3>(T(.5));
  const auto target = location - points[0];
  for (int iteration = 0; iteration < 40; ++iteration)
  {
    viskores::Vec<T, 3> mapped, j[3], delta;
    Evaluate(points, pc, mapped, j);
    const auto rhs = mapped - target;
    if (!Solve(j, rhs, delta))
      return false;
    const T change = viskores::Max(viskores::Abs(delta[0]),
                                   viskores::Max(viskores::Abs(delta[1]), viskores::Abs(delta[2])));
    if (change <= T(128) * std::numeric_limits<T>::epsilon())
    {
      pc -= delta;
      return true;
    }
    T factor = T(1);
    viskores::Vec<T, 3> candidate, trial, unused[3];
    for (int backtrack = 0; backtrack < 12; ++backtrack)
    {
      candidate = pc - factor * delta;
      Evaluate(points, candidate, trial, unused);
      const auto error = trial - target;
      if (viskores::Dot(error, error) <= viskores::Dot(rhs, rhs))
        break;
      factor *= T(.5);
    }
    pc = candidate;
  }
  return false;
}
using Patch = viskores::Vec<viskores::Vec3f_64, 4>;
VISKORES_EXEC_CONT inline bool Less(const viskores::Vec3f_64& a, const viskores::Vec3f_64& b)
{
  for (int c = 0; c < 3; ++c)
    if (a[c] != b[c])
      return a[c] < b[c];
  return false;
}
VISKORES_EXEC_CONT inline Patch Canonical(const Patch& input)
{
  int first = 0;
  for (int i = 1; i < 4; ++i)
    if (Less(input[i], input[first]))
      first = i;
  const int direction = Less(input[(first + 1) % 4], input[(first + 3) % 4]) ? 1 : 3;
  Patch result;
  for (int i = 0; i < 4; ++i)
    result[i] = input[(first + i * direction) % 4];
  return result;
}
// Solve the two projected bilinear equations, retaining both isolated roots.
// A ray contained in a patch/ruling has no isolated event on that patch; its
// endpoints are found on the adjacent faces of the closed cell.
VISKORES_EXEC_CONT inline int Intersections(const Patch& input,
                                            const viskores::Vec3f_64& origin,
                                            const viskores::Vec3f_64& ray,
                                            double distances[2])
{
  const auto p = Canonical(input);
  const auto a = p[0] - origin, b = p[1] - p[0], c = p[3] - p[0], d = (p[2] - p[1]) - (p[3] - p[0]);
  int k = 0;
  for (int axis = 1; axis < 3; ++axis)
    if (viskores::Abs(ray[axis]) > viskores::Abs(ray[k]))
      k = axis;
  if (ray[k] == 0.)
    return 0;
  double A[2], B[2], C[2], D[2];
  for (int i = 0; i < 2; ++i)
  {
    const int axis = (k + 1 + i) % 3;
    const double ratio = ray[axis] / ray[k];
    A[i] = a[axis] - ratio * a[k];
    B[i] = b[axis] - ratio * b[k];
    C[i] = c[axis] - ratio * c[k];
    D[i] = d[axis] - ratio * d[k];
  }
  const double q2 = viskores::DifferenceOfProducts(B[0], D[1], B[1], D[0]);
  const double q1 = viskores::DifferenceOfProducts(A[0], D[1], A[1], D[0]) +
    viskores::DifferenceOfProducts(B[0], C[1], B[1], C[0]);
  const double q0 = viskores::DifferenceOfProducts(A[0], C[1], A[1], C[0]);
  const double eps = 128. * std::numeric_limits<double>::epsilon();
  const double scale =
    viskores::Max(viskores::Abs(q0), viskores::Max(viskores::Abs(q1), viskores::Abs(q2)));
  double roots[2];
  int count = 0;
  if (viskores::Abs(q2) <= eps * scale)
  {
    if (viskores::Abs(q1) <= eps * scale)
      return 0;
    roots[count++] = -q0 / q1;
  }
  else
  {
    double discriminant = viskores::DifferenceOfProducts(q1, q1, 4. * q2, q0);
    const double error = eps * (q1 * q1 + viskores::Abs(4. * q2 * q0));
    if (discriminant < -error)
      return 0;
    discriminant = viskores::Max(0., discriminant);
    const double square = viskores::Sqrt(discriminant);
    const double q = -.5 * (q1 + (q1 < 0. ? -square : square));
    if (q == 0.)
      roots[count++] = -q1 / (2. * q2);
    else
    {
      roots[count++] = q / q2;
      if (discriminant > 0.)
        roots[count++] = q0 / q;
    }
  }
  int hits = 0;
  for (int root = 0; root < count; ++root)
  {
    double u = roots[root];
    if (!viskores::IsFinite(u) || u < -eps || u > 1. + eps)
      continue;
    const double denominator0 = C[0] + D[0] * u, denominator1 = C[1] + D[1] * u;
    const int equation = viskores::Abs(denominator0) > viskores::Abs(denominator1) ? 0 : 1;
    const double denominator = equation == 0 ? denominator0 : denominator1;
    if (denominator == 0.)
      continue;
    double v = -(A[equation] + B[equation] * u) / denominator;
    if (!viskores::IsFinite(v) || v < -eps || v > 1. + eps)
      continue;
    u = viskores::Clamp(u, 0., 1.);
    v = viskores::Clamp(v, 0., 1.);
    const auto point = a + u * b + v * c + (u * v) * d;
    const double distance = point[k] / ray[k];
    const auto residual = point - distance * ray;
    const double size = viskores::Magnitude(a) + viskores::Magnitude(b) + viskores::Magnitude(c) +
      viskores::Magnitude(d);
    if (!viskores::IsFinite(distance) || viskores::Magnitude(residual) > 4. * eps * size)
      continue;
    if (hits &&
        viskores::Abs(distance - distances[0]) <= eps * viskores::Max(1., viskores::Abs(distance)))
      continue;
    distances[hits++] = distance;
  }
  return hits;
}
VISKORES_EXEC_CONT inline double DotError(const viskores::Vec3f_64& a,
                                          const viskores::Vec3f_64& b,
                                          double& error)
{
  const auto products = a * b;
  error = 32. * std::numeric_limits<double>::epsilon() *
    (viskores::Abs(products[0]) + viskores::Abs(products[1]) + viskores::Abs(products[2]));
  return viskores::Dot(a, b);
}
VISKORES_EXEC_CONT inline double SignOutsideError(double value, double error)
{
  return viskores::Abs(value) <= error ? 0. : value;
}
// Shared by every planar triangle/quad ownership predicate, independent of
// cell height, shape, local numbering, and the quad's parameterization.
VISKORES_EXEC_CONT inline double PlanarDot(const viskores::Vec3f_64& normal,
                                           const viskores::Vec3f_64& vector)
{
  const auto products = normal * vector;
  const double value = viskores::Dot(normal, vector);
  const double error = 8. * std::numeric_limits<double>::epsilon() *
    (viskores::Abs(products[0]) + viskores::Abs(products[1]) + viskores::Abs(products[2]));
  return viskores::Abs(value) <= error ? 0. : value;
}
VISKORES_EXEC_CONT inline bool IsPlanar(const Patch& input)
{
  const auto p = Canonical(input);
  const auto normal = viskores::Cross(p[1] - p[0], p[3] - p[0]);
  double scale = 0.;
  for (int v = 1; v < 4; ++v)
    scale = viskores::Max(scale, viskores::Magnitude(p[v] - p[0]));
  return viskores::Abs(viskores::Dot(normal, p[2] - p[0])) <=
    128. * std::numeric_limits<double>::epsilon() * scale * viskores::Magnitude(normal);
}
VISKORES_EXEC_CONT inline bool OwnsPlanar(Patch p,
                                          const viskores::Vec3f_64& location,
                                          const viskores::Vec3f_64& ray,
                                          const viskores::Vec3f_64& inward)
{
  for (int a = 0; a < 4; ++a)
    for (int b = a + 1; b < 4; ++b)
      if (Less(p[b], p[a]))
      {
        const auto swap = p[a];
        p[a] = p[b];
        p[b] = swap;
      }
  const auto normal = viskores::Cross(p[1] - p[0], p[2] - p[0]);
  double side = PlanarDot(normal, location - p[0]);
  if (side == 0.)
    side = PlanarDot(normal, ray);
  for (int axis = 0; side == 0. && axis < 3; ++axis)
    side = normal[axis];
  return (side > 0.) == (viskores::Dot(normal, inward) > 0.);
}
// Classify an exact/near boundary from its canonical implicit quadratic.
// Check the forward ray's linear and quadratic terms before world-axis ties:
// tangent rays can curve into or out of a bilinear face without lying in it.
VISKORES_EXEC_CONT inline bool Owns(const Patch& input,
                                    const viskores::Vec3f_64& location,
                                    const viskores::Vec3f_64& ray,
                                    const viskores::Vec3f_64& inward)
{
  const auto p = Canonical(input);
  const auto b = p[1] - p[0], c = p[3] - p[0], d = (p[2] - p[1]) - (p[3] - p[0]),
             x = location - p[0];
  const auto U = viskores::Cross(c, d), V = viskores::Cross(d, b), W = viskores::Cross(b, c);
  double detError;
  const double determinant = DotError(b, U, detError);
  if (IsPlanar(p))
    return OwnsPlanar(p, location, ray, inward);
  double eu, ev, ew;
  const double u = DotError(U, x, eu), v = DotError(V, x, ev), w = DotError(W, x, ew);
  const double eps = 32. * std::numeric_limits<double>::epsilon();
  const double value = viskores::DifferenceOfProducts(determinant, w, u, v);
  const double error = viskores::Abs(determinant) * ew + viskores::Abs(w) * detError +
    viskores::Abs(u) * ev + viskores::Abs(v) * eu +
    eps * (viskores::Abs(determinant * w) + viskores::Abs(u * v));
  double side = SignOutsideError(value, error);
  const auto gradient = determinant * W - v * U - u * V;
  if (side == 0.)
  {
    double er, es, et;
    const double r = DotError(U, ray, er), s = DotError(V, ray, es), t = DotError(W, ray, et);
    const double first = determinant * t - u * s - v * r;
    const double firstError = viskores::Abs(determinant) * et + viskores::Abs(t) * detError +
      viskores::Abs(u) * es + viskores::Abs(s) * eu + viskores::Abs(v) * er +
      viskores::Abs(r) * ev +
      eps * (viskores::Abs(determinant * t) + viskores::Abs(u * s) + viskores::Abs(v * r));
    side = SignOutsideError(first, firstError);
    if (side == 0.)
      side = SignOutsideError(
        -r * s, viskores::Abs(r) * es + viskores::Abs(s) * er + eps * viskores::Abs(r * s));
    for (int axis = 0; axis < 3 && side == 0.; ++axis)
      side = gradient[axis];
  }
  return (side > 0.) == (viskores::Dot(gradient, inward) > 0.);
}
}
}
}
}
