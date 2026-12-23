//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#ifndef viskores_rendering_raytracing_BVH_Traverser_h
#define viskores_rendering_raytracing_BVH_Traverser_h

#include <viskores/rendering/raytracing/BoundingVolumeHierarchy.h>
#include <viskores/rendering/raytracing/Ray.h>
#include <viskores/rendering/raytracing/RayTracingTypeDefs.h>

#include <viskores/cont/Algorithm.h>
#include <viskores/cont/ErrorBadValue.h>

#include <type_traits>
#include <viskores/worklet/DispatcherMapField.h>
#include <viskores/worklet/WorkletMapField.h>

namespace viskores
{
namespace rendering
{
namespace raytracing
{
#define END_FLAG -1000000000

template <typename BVHPortalType, typename Precision>
VISKORES_EXEC inline bool IntersectAABB(const BVHPortalType& bvh,
                                        const viskores::Int32& currentNode,
                                        const viskores::Vec<Precision, 3>& originDir,
                                        const viskores::Vec<Precision, 3>& invDir,
                                        const Precision& closestDistance,
                                        bool& hitLeftChild,
                                        bool& hitRightChild,
                                        const Precision& minDistance) //Find hit after this distance
{
  viskores::Vec4f_32 first4 = bvh.Get(currentNode);
  viskores::Vec4f_32 second4 = bvh.Get(currentNode + 1);
  viskores::Vec4f_32 third4 = bvh.Get(currentNode + 2);

  if constexpr (std::is_same<Precision, viskores::Float64>::value)
  {
    const viskores::Vec<Precision, 3> low[2] = { { first4[0], first4[1], first4[2] },
                                                 { second4[2], second4[3], third4[0] } };
    const viskores::Vec<Precision, 3> high[2] = { { first4[3], second4[0], second4[1] },
                                                  { third4[1], third4[2], third4[3] } };
    Precision nearDistances[2] = { minDistance, minDistance };
    Precision farDistances[2] = { closestDistance, closestDistance };
    for (int child = 0; child < 2; ++child)
      for (int axis = 0; axis < 3; ++axis)
      {
        // A zero reciprocal marks an exactly parallel ray. In this case
        // originDir stores the origin itself, avoiding 0*infinity and the
        // directional bias introduced by replacing zero with a small epsilon.
        if (invDir[axis] == 0.)
        {
          if (originDir[axis] < low[child][axis] || originDir[axis] > high[child][axis])
          {
            nearDistances[child] = viskores::Infinity<Precision>();
            farDistances[child] = -viskores::Infinity<Precision>();
            break;
          }
        }
        else
        {
          const auto a = low[child][axis] * invDir[axis] - originDir[axis];
          const auto b = high[child][axis] * invDir[axis] - originDir[axis];
          nearDistances[child] = viskores::Max(nearDistances[child], viskores::Min(a, b));
          farDistances[child] = viskores::Min(farDistances[child], viskores::Max(a, b));
        }
      }
    hitLeftChild = farDistances[0] >= nearDistances[0];
    hitRightChild = farDistances[1] >= nearDistances[1];
    return nearDistances[0] > nearDistances[1];
  }

  Precision xmin0 = first4[0] * invDir[0] - originDir[0];
  Precision ymin0 = first4[1] * invDir[1] - originDir[1];
  Precision zmin0 = first4[2] * invDir[2] - originDir[2];
  Precision xmax0 = first4[3] * invDir[0] - originDir[0];
  Precision ymax0 = second4[0] * invDir[1] - originDir[1];
  Precision zmax0 = second4[1] * invDir[2] - originDir[2];

  Precision min0 = viskores::Max(
    viskores::Max(viskores::Max(viskores::Min(ymin0, ymax0), viskores::Min(xmin0, xmax0)),
                  viskores::Min(zmin0, zmax0)),
    minDistance);
  Precision max0 = viskores::Min(
    viskores::Min(viskores::Min(viskores::Max(ymin0, ymax0), viskores::Max(xmin0, xmax0)),
                  viskores::Max(zmin0, zmax0)),
    closestDistance);
  hitLeftChild = (max0 >= min0);

  Precision xmin1 = second4[2] * invDir[0] - originDir[0];
  Precision ymin1 = second4[3] * invDir[1] - originDir[1];
  Precision zmin1 = third4[0] * invDir[2] - originDir[2];
  Precision xmax1 = third4[1] * invDir[0] - originDir[0];
  Precision ymax1 = third4[2] * invDir[1] - originDir[1];
  Precision zmax1 = third4[3] * invDir[2] - originDir[2];

  Precision min1 = viskores::Max(
    viskores::Max(viskores::Max(viskores::Min(ymin1, ymax1), viskores::Min(xmin1, xmax1)),
                  viskores::Min(zmin1, zmax1)),
    minDistance);
  Precision max1 = viskores::Min(
    viskores::Min(viskores::Min(viskores::Max(ymin1, ymax1), viskores::Max(xmin1, xmax1)),
                  viskores::Max(zmin1, zmax1)),
    closestDistance);
  hitRightChild = (max1 >= min1);
  return (min0 > min1);
}

class BVHTraverser
{
public:
  class Intersector : public viskores::worklet::WorkletMapField
  {
  private:
    VISKORES_EXEC
    inline viskores::Float32 rcp(viskores::Float32 f) const { return 1.0f / f; }
    VISKORES_EXEC
    inline viskores::Float32 rcp_safe(viskores::Float32 f) const
    {
      return rcp((viskores::Abs(f) < 1e-8f) ? 1e-8f : f);
    }
    VISKORES_EXEC
    inline viskores::Float64 rcp(viskores::Float64 f) const { return 1.0 / f; }
    VISKORES_EXEC
    inline viskores::Float64 rcp_safe(viskores::Float64 f) const
    {
      return rcp((viskores::Abs(f) < 1e-8f) ? 1e-8f : f);
    }

  public:
    VISKORES_CONT
    Intersector() {}
    using ControlSignature = void(FieldIn,
                                  FieldIn,
                                  FieldOut,
                                  FieldIn,
                                  FieldIn,
                                  FieldOut,
                                  FieldOut,
                                  FieldOut,
                                  WholeArrayIn,
                                  ExecObject leafIntersector,
                                  WholeArrayIn,
                                  WholeArrayIn);
    using ExecutionSignature = void(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12);


    template <typename PointPortalType,
              typename Precision,
              typename LeafType,
              typename InnerNodePortalType,
              typename LeafPortalType>
    VISKORES_EXEC void operator()(const viskores::Vec<Precision, 3>& dir,
                                  const viskores::Vec<Precision, 3>& origin,
                                  Precision& distance,
                                  const Precision& minDistance,
                                  const Precision& maxDistance,
                                  Precision& minU,
                                  Precision& minV,
                                  viskores::Id& hitIndex,
                                  const PointPortalType& points,
                                  LeafType& leafIntersector,
                                  const InnerNodePortalType& flatBVH,
                                  const LeafPortalType& leafs) const
    {
      this->Traverse<false>(dir,
                            origin,
                            distance,
                            minDistance,
                            maxDistance,
                            minU,
                            minV,
                            hitIndex,
                            points,
                            leafIntersector,
                            flatBVH,
                            leafs);
    }

  protected:
    // Enable tracing only for the singleton traversal regression.
    template <bool Trace,
              typename PointPortalType,
              typename Precision,
              typename LeafType,
              typename InnerNodePortalType,
              typename LeafPortalType>
    VISKORES_EXEC void Traverse(const viskores::Vec<Precision, 3>& dir,
                                const viskores::Vec<Precision, 3>& origin,
                                Precision& distance,
                                const Precision& minDistance,
                                const Precision& maxDistance,
                                Precision& minU,
                                Precision& minV,
                                viskores::Id& hitIndex,
                                const PointPortalType& points,
                                LeafType& leafIntersector,
                                const InnerNodePortalType& flatBVH,
                                const LeafPortalType& leafs,
                                viskores::Vec<Precision, 10>* trace = nullptr) const
    {
      Precision closestDistance = maxDistance;
      distance = maxDistance;
      hitIndex = -1;

      viskores::Vec<Precision, 3> invDir;
      invDir[0] = rcp_safe(dir[0]);
      invDir[1] = rcp_safe(dir[1]);
      invDir[2] = rcp_safe(dir[2]);
      viskores::Int32 currentNode;

      constexpr viskores::Int32 stackSize = 64;
      viskores::Int32 todo[stackSize];
      viskores::Int32 stackptr = 0;
      bool stackOverflow = false;
      viskores::Int32 barrier = (viskores::Int32)END_FLAG;
      currentNode = 0;

      todo[stackptr] = barrier;

      viskores::Vec<Precision, 3> originDir = origin * invDir;
      if constexpr (std::is_same<Precision, viskores::Float64>::value)
        for (int axis = 0; axis < 3; ++axis)
        {
          invDir[axis] = dir[axis] == 0. ? 0. : 1. / dir[axis];
          originDir[axis] = dir[axis] == 0. ? origin[axis] : origin[axis] * invDir[axis];
        }

      if constexpr (Trace)
      {
        *trace = viskores::Vec<Precision, 10>(-1);
        (*trace)[0] = minDistance;
        (*trace)[1] = maxDistance;
        (*trace)[9] = 0;
      }

      while (currentNode != END_FLAG && !stackOverflow)
      {
        if (currentNode > -1)
        {


          bool hitLeftChild, hitRightChild;
          bool rightCloser = IntersectAABB(flatBVH,
                                           currentNode,
                                           originDir,
                                           invDir,
                                           closestDistance,
                                           hitLeftChild,
                                           hitRightChild,
                                           minDistance);

          if constexpr (Trace)
            if (currentNode == 0)
            {
              (*trace)[2] = hitLeftChild;
              (*trace)[3] = hitRightChild;
              (*trace)[4] = rightCloser;
            }

          if (!hitLeftChild && !hitRightChild)
          {
            currentNode = todo[stackptr];
            stackptr--;
          }
          else
          {
            viskores::Vec4f_32 children = flatBVH.Get(currentNode + 3); //Children.Get(currentNode);
            viskores::Int32 leftChild;
            memcpy(&leftChild, &children[0], 4);
            viskores::Int32 rightChild;
            memcpy(&rightChild, &children[1], 4);
            if constexpr (Trace)
              if (currentNode == 0)
              {
                (*trace)[5] = static_cast<Precision>(leftChild);
                (*trace)[6] = static_cast<Precision>(rightChild);
              }
            currentNode = (hitLeftChild) ? leftChild : rightChild;
            if (hitLeftChild && hitRightChild)
            {
              if (rightCloser)
              {
                currentNode = rightChild;
                if (stackptr == stackSize - 1)
                  stackOverflow = true;
                else
                {
                  stackptr++;
                  todo[stackptr] = leftChild;
                }
              }
              else
              {
                if (stackptr == stackSize - 1)
                  stackOverflow = true;
                else
                {
                  stackptr++;
                  todo[stackptr] = rightChild;
                }
              }
            }
          }
        } // if inner node

        if (currentNode < 0 && currentNode != barrier) //check register usage
        {
          currentNode = -currentNode - 1; //swap the neg address
          if constexpr (Trace)
          {
            if ((*trace)[9] == 0)
              (*trace)[7] = static_cast<Precision>(currentNode);
            ++(*trace)[9];
          }
          leafIntersector.IntersectLeaf(currentNode,
                                        origin,
                                        dir,
                                        points,
                                        hitIndex,
                                        closestDistance,
                                        minU,
                                        minV,
                                        leafs,
                                        minDistance);
          currentNode = todo[stackptr];
          stackptr--;
        } // if leaf node

      } //while

      // Stack overflow stops traversal with deferred subtrees unchecked. This ray can miss a hit or
      // return one farther than the true closest hit.
      // TODO: Report overflow from device code, then rerun affected rays with a traversal strategy
      // that handles arbitrary depth, such as stackless traversal or a spill stack.

      if constexpr (Trace)
        (*trace)[8] = static_cast<Precision>(hitIndex);
      if (hitIndex != -1)
        distance = closestDistance;
    } // ()
  };


  template <typename Precision, typename LeafIntersectorType>
  VISKORES_CONT void IntersectRays(Ray<Precision>& rays,
                                   LinearBVH& bvh,
                                   LeafIntersectorType& leafIntersector,
                                   viskores::cont::CoordinateSystem& coordsHandle)
  {
    // The node and leaf storage is not valid until Construct has completed.
    if (!bvh.GetIsConstructed())
      throw viskores::cont::ErrorBadValue("Cannot traverse an unconstructed BVH");
    if (bvh.GetNumberOfAABBs() == 0)
    {
      // An empty tree has no leaves to test, so report every ray as a miss at MaxDistance.
      rays.HitIdx.AllocateAndFill(rays.NumRays, -1);
      viskores::cont::Algorithm::Copy(rays.MaxDistance, rays.Distance);
      return;
    }
    viskores::worklet::DispatcherMapField<Intersector> intersectDispatch;
    intersectDispatch.Invoke(rays.Dir,
                             rays.Origin,
                             rays.Distance,
                             rays.MinDistance,
                             rays.MaxDistance,
                             rays.U,
                             rays.V,
                             rays.HitIdx,
                             coordsHandle,
                             leafIntersector,
                             bvh.FlatBVH,
                             bvh.Leafs);
  }
}; // BVHTraverser
#undef END_FLAG
}
}
} //namespace viskores::rendering::raytracing
#endif //viskores_rendering_raytracing_BVHTraverser_h
