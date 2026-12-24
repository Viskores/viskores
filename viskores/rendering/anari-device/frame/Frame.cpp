//=============================================================================
//
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//
//=============================================================================

#include "Frame.h"
// std
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <random>
#include <stdexcept>
#include <thread>

#include <limits>
#include <memory>
#include <numeric>
#include <scene/World.h>
#include <scene/volume/TransferFunction1D.h>
#include <scene/volume/spatial_field/StructuredRectilinearField.h>
#include <scene/volume/spatial_field/StructuredRegularField.h>
#include <viskores/cont/CellSetSingleType.h>

#include <viskores/cont/Algorithm.h>
#include <viskores/cont/ArrayCopy.h>
#include <viskores/cont/ArrayHandleBasic.h>
#include <viskores/cont/ArrayHandleGroupVec.h>
#include <viskores/cont/ArrayHandleIndex.h>

#include <viskores/cont/Invoker.h>
#include <viskores/rendering/raytracing/Logger.h>
#include <viskores/worklet/WorkletMapField.h>

namespace viskores_device
{

struct AMRCoverageCache
{
  struct Entry
  {
    bool Enabled = false;
    uint32_t Group = 0, Level = 0;
    helium::IntrusivePtr<SpatialField> Field;
    helium::TimeStamp Version = 0;
    std::array<float, 16> Matrix{};
    std::uint64_t GeometryVersion = 0;
    std::vector<viskores::Id> Retained, PointIds;
    viskores::cont::DataSet Prepared;
    std::size_t PayloadBytes = 0;
  };
  bool Ready = false;
#ifdef VISKORES_ENABLE_MPI
  MPI_Comm Communicator = MPI_COMM_NULL;
#endif
  std::vector<Entry> Entries;
  std::size_t Bytes() const
  {
    std::size_t bytes = this->Entries.capacity() * sizeof(Entry);
    for (const auto& entry : this->Entries)
      bytes += (entry.Retained.capacity() + entry.PointIds.capacity()) * sizeof(viskores::Id) +
        entry.PayloadBytes;
    return bytes;
  }
};

namespace
{
struct VolumeFragment
{
  viskores::Id Pixel;
  viskores::Float32 Distance;
  viskores::Vec4f_32 Color;
};

struct FragmentLess
{
  VISKORES_EXEC_CONT bool operator()(const VolumeFragment& a, const VolumeFragment& b) const
  {
    if (a.Pixel != b.Pixel)
      return a.Pixel < b.Pixel;
    if (a.Distance != b.Distance)
      return a.Distance < b.Distance;
    // Canonical ties avoid depending on enumeration, addresses or optional IDs.
    for (int c = 0; c < 4; ++c)
      if (a.Color[c] != b.Color[c])
        return a.Color[c] < b.Color[c];
    return false;
  }
};

struct InitializeVolumeFragments : viskores::worklet::WorkletMapField
{
  viskores::Id Pixels;
  explicit InitializeVolumeFragments(viskores::Id pixels)
    : Pixels(pixels)
  {
  }
  using ControlSignature = void(FieldIn, FieldOut);
  using ExecutionSignature = void(_1, _2);
  VISKORES_EXEC void operator()(viskores::Id index, VolumeFragment& fragment) const
  {
    fragment = { index % Pixels, viskores::Infinity32(), viskores::Vec4f_32(0.f) };
  }
};

struct StoreVolumeFragments : viskores::worklet::WorkletMapField
{
  viskores::Id Offset;
  VISKORES_CONT explicit StoreVolumeFragments(viskores::Id offset)
    : Offset(offset)
  {
  }
  using ControlSignature = void(FieldIn, FieldIn, FieldIn, WholeArrayInOut);
  using ExecutionSignature = void(_1, _2, _3, _4);
  template <typename Portal>
  VISKORES_EXEC void operator()(viskores::Id pixel,
                                viskores::Float32 depth,
                                const viskores::Vec4f_32& color,
                                const Portal& fragments) const
  {
    fragments.Set(this->Offset + pixel, VolumeFragment{ pixel, depth, color });
  }
};

struct CompositeVolumeFragments : viskores::worklet::WorkletMapField
{
  viskores::Id Count;
  VISKORES_CONT explicit CompositeVolumeFragments(viskores::Id count)
    : Count(count)
  {
  }
  using ControlSignature = void(FieldIn, WholeArrayIn, FieldInOut, FieldInOut);
  using ExecutionSignature = void(_1, _2, _3, _4);
  template <typename Portal>
  VISKORES_EXEC void operator()(viskores::Id pixel,
                                const Portal& fragments,
                                viskores::Vec4f_32& color,
                                viskores::Float32& depth) const
  {
    viskores::Vec4f_32 volumeColor(0.f);
    for (viskores::Id i = 0; i < this->Count; ++i)
    {
      const auto fragment = fragments.Get(pixel * this->Count + i);
      depth = viskores::Min(depth, fragment.Distance);
      volumeColor += fragment.Color * (1.f - volumeColor[3]);
    }
    color = volumeColor + color * (1.f - volumeColor[3]);
  }
};

using InstancedVolume = std::pair<Volume*, const Instance*>;

struct AMRProfile
{
  using Clock = std::chrono::steady_clock;
  Clock::time_point Begin = Clock::now();
  double Validation = 0., Exchange = 0., Selection = 0., Compaction = 0.;
  std::size_t LocalCells = 0, ReceivedRecords = 0, SentRecords = 0, Candidates = 0;
  std::size_t WorkingBytes = 0, PreparedBytes = 0, CacheBytes = 0;
  bool CacheHit = false, ScalarRefresh = false;
  static double Seconds(Clock::time_point begin)
  {
    return std::chrono::duration<double>(Clock::now() - begin).count();
  }
  void Publish() const
  {
    auto* logger = viskores::rendering::raytracing::Logger::GetInstance();
    logger->AddLogData("amr_prepare_seconds", Seconds(this->Begin));
    logger->AddLogData("amr_validation_seconds", this->Validation);
    logger->AddLogData("amr_exchange_seconds", this->Exchange);
    logger->AddLogData("amr_selection_seconds", this->Selection);
    logger->AddLogData("amr_compaction_seconds", this->Compaction);
    logger->AddLogData("amr_local_cells", this->LocalCells);
    logger->AddLogData("amr_received_records", this->ReceivedRecords);
    logger->AddLogData("amr_sent_records", this->SentRecords);
    logger->AddLogData("amr_candidate_tests", this->Candidates);
    logger->AddLogData("amr_working_bytes", this->WorkingBytes);
    logger->AddLogData("amr_prepared_bytes", this->PreparedBytes);
    logger->AddLogData("amr_cache_bytes", this->CacheBytes);
    logger->AddLogData("amr_cache_hit", this->CacheHit);
    logger->AddLogData("amr_scalar_refresh", this->ScalarRefresh);
  }
};

void LogVolumePhases(double trace, double exchange, double composite, std::size_t bytes)
{
  auto* logger = viskores::rendering::raytracing::Logger::GetInstance();
  logger->AddLogData("frame_volume_trace_seconds", trace);
  logger->AddLogData("frame_volume_exchange_seconds", exchange);
  logger->AddLogData("frame_volume_composite_seconds", composite);
  logger->AddLogData("frame_volume_buffer_bytes", bytes);
}

// Coverage uses retained source cells, so explicit ghosts never claim space.
struct AMRCell
{
  double Low[3], High[3];
  uint32_t Group, Level;
};

bool AMRIntersection(const AMRCell& a, const AMRCell& b, AMRCell& intersection)
{
  for (int axis = 0; axis < 3; ++axis)
  {
    intersection.Low[axis] = std::max(a.Low[axis], b.Low[axis]);
    intersection.High[axis] = std::min(a.High[axis], b.High[axis]);
    if (!(intersection.Low[axis] < intersection.High[axis]))
      return false;
  }
  return true;
}

// Certify a dense union combinatorially: every cell must occupy one unique
// Cartesian slot and every slot must be filled. No volume sums or tolerances
// may turn a small ghost hole into covered space.
bool AMRDenseBlock(const std::vector<AMRCell>& cells,
                   std::size_t begin,
                   std::size_t end,
                   std::size_t& scratchBytes)
{
  if (begin == end)
    return false;
  std::vector<double> axes[3];
  for (std::size_t i = begin; i < end; ++i)
    for (int a = 0; a < 3; ++a)
    {
      axes[a].push_back(cells[i].Low[a]);
      axes[a].push_back(cells[i].High[a]);
    }
  std::size_t slots = 1;
  for (const auto& axis : axes)
    scratchBytes += axis.capacity() * sizeof(double);
  for (auto& axis : axes)
  {
    std::sort(axis.begin(), axis.end());
    axis.erase(std::unique(axis.begin(), axis.end()), axis.end());
    const auto count = axis.size() - 1;
    if (!count || slots > (end - begin) / count)
      return false;
    slots *= count;
  }
  if (slots != end - begin)
    return false;
  std::vector<viskores::UInt8> occupied(slots, 0);
  scratchBytes += occupied.capacity();
  for (std::size_t i = begin; i < end; ++i)
  {
    std::size_t slot = 0, stride = 1;
    for (int a = 0; a < 3; ++a)
    {
      const auto at = std::lower_bound(axes[a].begin(), axes[a].end(), cells[i].Low[a]);
      if (at == axes[a].end() || at + 1 == axes[a].end() || *(at + 1) != cells[i].High[a])
        return false;
      slot += static_cast<std::size_t>(at - axes[a].begin()) * stride;
      stride *= axes[a].size() - 1;
    }
    if (occupied[slot])
      return false;
    occupied[slot] = 1;
  }
  return true;
}

// Coverage predicates require exact double bounds. The tracing LinearBVH stores
// Float32 nodes, so use a small control-side index without rounding these bounds.
struct AMRCellIndex
{
  struct Node
  {
    AMRCell Box{};
    uint32_t MaxLevel = 0;
    bool OneGroup = true;
    std::size_t Begin = 0, End = 0, Left = 0, Right = 0;
  };
  const std::vector<AMRCell>& Cells;
  std::vector<std::size_t> Order;
  std::vector<Node> Nodes;
  explicit AMRCellIndex(const std::vector<AMRCell>& cells)
    : Cells(cells)
    , Order(cells.size())
  {
    std::iota(this->Order.begin(), this->Order.end(), std::size_t(0));
    if (!cells.empty())
      this->Build(0, cells.size());
  }
  std::size_t Build(std::size_t begin, std::size_t end)
  {
    Node node;
    node.Begin = begin;
    node.End = end;
    node.Box = this->Cells[this->Order[begin]];
    for (std::size_t i = begin; i < end; ++i)
    {
      const auto& cell = this->Cells[this->Order[i]];
      node.MaxLevel = std::max(node.MaxLevel, cell.Level);
      node.OneGroup = node.OneGroup && cell.Group == node.Box.Group;
      for (int a = 0; a < 3; ++a)
      {
        node.Box.Low[a] = std::min(node.Box.Low[a], cell.Low[a]);
        node.Box.High[a] = std::max(node.Box.High[a], cell.High[a]);
      }
    }
    const auto id = this->Nodes.size();
    this->Nodes.push_back(node);
    if (end - begin > 8)
    {
      int axis = 0;
      for (int a = 1; a < 3; ++a)
        if (node.Box.High[a] - node.Box.Low[a] > node.Box.High[axis] - node.Box.Low[axis])
          axis = a;
      const auto middle = begin + (end - begin) / 2;
      std::nth_element(this->Order.begin() + begin,
                       this->Order.begin() + middle,
                       this->Order.begin() + end,
                       [&](std::size_t a, std::size_t b)
                       {
                         return this->Cells[a].Low[axis] + this->Cells[a].High[axis] <
                           this->Cells[b].Low[axis] + this->Cells[b].High[axis];
                       });
      const auto left = this->Build(begin, middle), right = this->Build(middle, end);
      this->Nodes[id].Left = left;
      this->Nodes[id].Right = right;
    }
    return id;
  }
  void Query(const AMRCell& box,
             std::vector<std::size_t>& candidates,
             std::size_t& tests,
             std::size_t id = 0) const
  {
    if (this->Nodes.empty())
      return;
    const auto& node = this->Nodes[id];
    AMRCell cut;
    if (node.MaxLevel < box.Level || (node.OneGroup && node.Box.Group != box.Group) ||
        !AMRIntersection(box, node.Box, cut))
      return;
    if (node.End - node.Begin <= 8)
    {
      for (auto i = node.Begin; i < node.End; ++i)
      {
        const auto at = this->Order[i];
        const auto& cell = this->Cells[at];
        if (cell.Group == box.Group && cell.Level >= box.Level)
        {
          ++tests;
          if (AMRIntersection(box, cell, cut))
            candidates.push_back(at);
        }
      }
    }
    else
    {
      this->Query(box, candidates, tests, node.Left);
      this->Query(box, candidates, tests, node.Right);
    }
  }
};

void RefreshAMRScalars(AMRCoverageCache::Entry& entry, AMRProfile& profile)
{
  const auto field = entry.Field->getDataSet().GetField("data");
  const bool pointData = field.GetAssociation() == viskores::cont::Field::Association::Points;
  viskores::cont::ArrayHandle<double> source;
  viskores::cont::ArrayCopy(field.GetData(), source);
  const auto data = source.ReadPortal();
  const auto& ids = pointData ? entry.PointIds : entry.Retained;
  std::vector<double> values;
  values.reserve(ids.size());
  for (auto id : ids)
    values.push_back(data.Get(id));
  profile.WorkingBytes =
    std::max(profile.WorkingBytes,
             static_cast<std::size_t>(source.GetNumberOfValues()) * sizeof(double) +
               values.capacity() * sizeof(double));
  viskores::cont::DataSet updated;
  updated.SetCellSet(entry.Prepared.GetCellSet());
  updated.AddCoordinateSystem(entry.Prepared.GetCoordinateSystem());
  if (pointData)
    updated.AddPointField("data", viskores::cont::make_ArrayHandleMove(std::move(values)));
  else
    updated.AddCellField("data", viskores::cont::make_ArrayHandleMove(std::move(values)));
  entry.Prepared = std::move(updated);
  entry.PayloadBytes = entry.PointIds.size() * sizeof(viskores::Vec3f_64) +
    entry.Retained.size() * 8 * sizeof(viskores::Id) + ids.size() * sizeof(double);
}

std::vector<viskores::cont::DataSet> PrepareAMR(const std::vector<InstancedVolume>& volumes,
                                                AMRCoverageCache& cache
#ifdef VISKORES_ENABLE_MPI
                                                ,
                                                MPI_Comm communicator = MPI_COMM_NULL
#endif
)
{
  AMRProfile profile;
  int enabled = 0;
  for (const auto& item : volumes)
    enabled = enabled || item.first->amrEnabled();
#ifdef VISKORES_ENABLE_MPI
  if (communicator != MPI_COMM_NULL)
  {
    int global = 0;
    MPI_Allreduce(&enabled, &global, 1, MPI_INT, MPI_MAX, communicator);
    enabled = global;
  }
#endif
  if (!enabled)
  {
    cache.Ready = false;
    cache.Entries.clear();
    return std::vector<viskores::cont::DataSet>(volumes.size());
  }
  std::exception_ptr error;
  auto agree = [&](bool failed)
  {
#ifdef VISKORES_ENABLE_MPI
    if (communicator != MPI_COMM_NULL)
    {
      int local = failed, global = 0;
      MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MAX, communicator);
      failed = global != 0;
    }
#endif
    if (failed)
    {
      if (error)
        std::rethrow_exception(error);
      throw std::runtime_error("AMR preparation failed on another rendering rank");
    }
  };
  const bool wasReady = cache.Ready;
  cache.Ready = false; // Publish a reusable cache only after collective success.
  bool dirty = !wasReady || cache.Entries.size() != volumes.size();
#ifdef VISKORES_ENABLE_MPI
  dirty = dirty || cache.Communicator != communicator;
#endif
  bool failed = false;
  std::vector<bool> refresh;
  try
  {
    cache.Entries.resize(volumes.size());
    refresh.resize(volumes.size(), false);
    for (std::size_t v = 0; v < volumes.size(); ++v)
    {
      auto& entry = cache.Entries[v];
      const auto* volume = static_cast<const TransferFunction1D*>(volumes[v].first);
      if (!volume->amrValid())
        throw std::runtime_error("AMR group and level must both be UInt32");
      dirty = dirty || entry.Enabled != volume->amrEnabled();
      if (!volume->amrEnabled())
      {
        entry = AMRCoverageCache::Entry{};
        continue;
      }
      const auto* field = volume->spatialField();
      if (!dynamic_cast<const StructuredRegularField*>(field) &&
          !dynamic_cast<const StructuredRectilinearField*>(field))
        throw std::runtime_error("AMR requires regular or rectilinear fields");
      std::array<float, 16> matrix{};
      for (int a = 0; a < 4; ++a)
        for (int b = 0; b < 4; ++b)
          matrix[a * 4 + b] =
            volumes[v].second ? volumes[v].second->matrix()(a, b) : (a == b ? 1.f : 0.f);
      dirty = dirty || entry.Group != volume->amrGroup() || entry.Level != volume->amrLevel() ||
        entry.Matrix != matrix;
      const bool changed =
        !wasReady || entry.Field.ptr != field || entry.Version != field->lastFinalized();
      dirty =
        dirty || entry.Field.ptr != field || entry.GeometryVersion != field->geometryVersion();
      refresh[v] = changed;
      entry.GeometryVersion = field->geometryVersion();
      entry.Enabled = true;
      entry.Group = volume->amrGroup();
      entry.Level = volume->amrLevel();
      entry.Matrix = matrix;
      // The strong reference prevents address reuse from masquerading as an unchanged source.
      entry.Field = const_cast<SpatialField*>(field);
      entry.Version = field->lastFinalized();
      profile.LocalCells += static_cast<std::size_t>(field->getDataSet().GetNumberOfCells());
    }
  }
  catch (...)
  {
    failed = true;
    error = std::current_exception();
  }
  agree(failed);
#ifdef VISKORES_ENABLE_MPI
  if (communicator != MPI_COMM_NULL)
  {
    int local = dirty, global = 0;
    MPI_Allreduce(&local, &global, 1, MPI_INT, MPI_MAX, communicator);
    dirty = global != 0;
  }
#endif
  profile.Validation = AMRProfile::Seconds(profile.Begin);
  auto finish = [&]()
  {
    std::vector<viskores::cont::DataSet> prepared;
    try
    {
      prepared.reserve(cache.Entries.size());
      for (const auto& entry : cache.Entries)
      {
        prepared.push_back(entry.Prepared);
        profile.PreparedBytes += entry.PayloadBytes;
      }
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
    profile.CacheBytes = cache.Bytes();
    profile.Publish();
#ifdef VISKORES_ENABLE_MPI
    cache.Communicator = communicator;
#endif
    cache.Ready = true;
    return prepared;
  };
  if (!dirty)
  {
    const auto begin = AMRProfile::Clock::now();
    try
    {
      for (std::size_t v = 0; v < cache.Entries.size(); ++v)
        if (refresh[v] && cache.Entries[v].Enabled)
        {
          RefreshAMRScalars(cache.Entries[v], profile);
          profile.ScalarRefresh = true;
        }
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
    profile.Compaction = AMRProfile::Seconds(begin);
    profile.CacheHit = true;
    return finish();
  }
  struct Block
  {
    AMRCell Box;
    std::size_t Begin, End;
    bool Dense;
  };
  std::vector<Block> blocks;
  std::vector<AMRCell> localCells, cells;
  std::vector<std::size_t> starts;
  try
  {
    // Geometry is changing collectively. Release the previous selection before
    // allocating exchange buffers; unchanged frames take the cache-hit path.
    for (auto& entry : cache.Entries)
    {
      entry.Prepared = {};
      entry.PayloadBytes = 0;
      std::vector<viskores::Id>().swap(entry.Retained);
      std::vector<viskores::Id>().swap(entry.PointIds);
    }
    starts.resize(volumes.size() + 1);
    for (std::size_t v = 0; v < cache.Entries.size(); ++v)
    {
      const auto& entry = cache.Entries[v];
      starts[v] = localCells.size();
      if (!entry.Enabled)
        continue;
      const auto source = entry.Field->getDataSet();
      const auto topology = source.GetCellSet();
      viskores::cont::ArrayHandle<viskores::Vec3f_64> coordinates;
      viskores::cont::ArrayCopy(source.GetCoordinateSystem().GetData(), coordinates);
      const auto xyz = coordinates.ReadPortal();
      for (viskores::Id id = 0; id < source.GetNumberOfCells(); ++id)
      {
        if (topology.GetCellShape(id) != viskores::CELL_SHAPE_HEXAHEDRON ||
            topology.GetNumberOfPointsInCell(id) != 8)
          throw std::runtime_error("AMR source must contain native hex cells");
        viskores::Id ids[8];
        topology.GetCellPointIds(id, ids);
        AMRCell box{};
        box.Group = entry.Group;
        box.Level = entry.Level;
        std::fill(box.Low, box.Low + 3, INFINITY);
        std::fill(box.High, box.High + 3, -INFINITY);
        viskores::Vec3f_64 points[8];
        for (int corner = 0; corner < 8; ++corner)
        {
          const auto p = xyz.Get(ids[corner]);
          auto& world = points[corner];
          for (int a = 0; a < 3; ++a)
          {
            world[a] = entry.Matrix[a * 4 + 3];
            for (int b = 0; b < 3; ++b)
              world[a] += double(entry.Matrix[a * 4 + b]) * p[b];
            if (!std::isfinite(world[a]))
              throw std::runtime_error("Nonfinite AMR coordinate");
            box.Low[a] = std::min(box.Low[a], world[a]);
            box.High[a] = std::max(box.High[a], world[a]);
          }
        }
        unsigned int corners = 0;
        for (const auto& point : points)
        {
          unsigned int bits = 0;
          for (int a = 0; a < 3; ++a)
          {
            if (!(box.Low[a] < box.High[a]) || (point[a] != box.Low[a] && point[a] != box.High[a]))
              throw std::runtime_error(
                "AMR cells must be nondegenerate and axis aligned in world space");
            if (point[a] == box.High[a])
              bits |= 1u << a;
          }
          corners |= 1u << bits;
        }
        if (corners != 255)
          throw std::runtime_error("Invalid AMR box corners");
        localCells.push_back(box);
      }
      if (starts[v] != localCells.size())
      {
        AMRCell box = localCells[starts[v]];
        for (std::size_t at = starts[v]; at < localCells.size(); ++at)
          for (int a = 0; a < 3; ++a)
          {
            box.Low[a] = std::min(box.Low[a], localCells[at].Low[a]);
            box.High[a] = std::max(box.High[a], localCells[at].High[a]);
          }
        std::size_t scratch = 0;
        const bool dense = AMRDenseBlock(localCells, starts[v], localCells.size(), scratch);
        profile.WorkingBytes =
          std::max(profile.WorkingBytes, localCells.capacity() * sizeof(AMRCell) + scratch);
        blocks.push_back({ box, starts[v], localCells.size(), dense });
      }
    }
    starts.back() = localCells.size();
  }
  catch (...)
  {
    failed = true;
    error = std::current_exception();
  }
  agree(failed);
  profile.Validation = AMRProfile::Seconds(profile.Begin);
  const auto exchangeBegin = AMRProfile::Clock::now();
#ifdef VISKORES_ENABLE_MPI
  if (communicator != MPI_COMM_NULL)
  {
    int ranks = 0;
    MPI_Comm_size(communicator, &ranks);
    std::vector<int> headerCounts, headerOffsets, sendCounts, sendOffsets, receiveCounts,
      receiveOffsets;
    std::vector<double> headers, allHeaders, send, receive;
    try
    {
      headerCounts.resize(ranks);
      headerOffsets.resize(ranks);
      sendCounts.resize(ranks);
      sendOffsets.resize(ranks);
      receiveCounts.resize(ranks);
      receiveOffsets.resize(ranks);
      if (blocks.size() > std::size_t(INT_MAX / 8))
        throw std::runtime_error("AMR block headers exceed MPI limits");
      for (const auto& block : blocks)
      {
        headers.insert(headers.end(), block.Box.Low, block.Box.Low + 3);
        headers.insert(headers.end(), block.Box.High, block.Box.High + 3);
        headers.push_back(block.Box.Group);
        headers.push_back(block.Box.Level);
      }
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
    const int headerCount = static_cast<int>(headers.size());
    MPI_Allgather(&headerCount, 1, MPI_INT, headerCounts.data(), 1, MPI_INT, communicator);
    auto offsets = [](const std::vector<int>& counts, std::vector<int>& positions)
    {
      int total = 0;
      for (std::size_t i = 0; i < counts.size(); ++i)
      {
        if (counts[i] > INT_MAX - total)
          throw std::runtime_error("AMR exchange exceeds MPI count limits");
        positions[i] = total;
        total += counts[i];
      }
      return total;
    };
    try
    {
      allHeaders.resize(offsets(headerCounts, headerOffsets));
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
    MPI_Allgatherv(headers.data(),
                   headerCount,
                   MPI_DOUBLE,
                   allHeaders.data(),
                   headerCounts.data(),
                   headerOffsets.data(),
                   MPI_DOUBLE,
                   communicator);
    try
    {
      for (int rank = 0; rank < ranks; ++rank)
      {
        sendOffsets[rank] = static_cast<int>(send.size());
        for (const auto& block : blocks)
        {
          bool wanted = false;
          for (int at = headerOffsets[rank];
               !wanted && at < headerOffsets[rank] + headerCounts[rank];
               at += 8)
          {
            if (allHeaders[at + 6] != double(block.Box.Group) ||
                allHeaders[at + 7] > double(block.Box.Level))
              continue;
            AMRCell target{}, cut;
            std::copy_n(allHeaders.data() + at, 3, target.Low);
            std::copy_n(allHeaders.data() + at + 3, 3, target.High);
            wanted = AMRIntersection(block.Box, target, cut);
          }
          if (!wanted)
            continue;
          for (std::size_t id = block.Begin; id < (block.Dense ? block.Begin + 1 : block.End); ++id)
          {
            if (send.size() > std::size_t(INT_MAX - 8))
              throw std::runtime_error("AMR cell payload exceeds MPI count limits");
            const auto& cell = block.Dense ? block.Box : localCells[id];
            send.insert(send.end(), cell.Low, cell.Low + 3);
            send.insert(send.end(), cell.High, cell.High + 3);
            send.push_back(cell.Group);
            send.push_back(cell.Level);
          }
        }
        sendCounts[rank] = static_cast<int>(send.size()) - sendOffsets[rank];
      }
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
    MPI_Alltoall(sendCounts.data(), 1, MPI_INT, receiveCounts.data(), 1, MPI_INT, communicator);
    try
    {
      receive.resize(offsets(receiveCounts, receiveOffsets));
      cells.resize(receive.size() / 8);
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
    MPI_Alltoallv(send.data(),
                  sendCounts.data(),
                  sendOffsets.data(),
                  MPI_DOUBLE,
                  receive.data(),
                  receiveCounts.data(),
                  receiveOffsets.data(),
                  MPI_DOUBLE,
                  communicator);
    for (std::size_t i = 0; i < cells.size(); ++i)
    {
      std::copy_n(receive.data() + 8 * i, 3, cells[i].Low);
      std::copy_n(receive.data() + 8 * i + 3, 3, cells[i].High);
      cells[i].Group = static_cast<uint32_t>(receive[8 * i + 6]);
      cells[i].Level = static_cast<uint32_t>(receive[8 * i + 7]);
    }
    profile.SentRecords = send.size() / 8;
    profile.WorkingBytes = std::max(
      profile.WorkingBytes,
      (localCells.capacity() + cells.capacity()) * sizeof(AMRCell) +
        blocks.capacity() * sizeof(Block) +
        (headers.capacity() + allHeaders.capacity() + send.capacity() + receive.capacity()) *
          sizeof(double) +
        std::size_t(ranks) * 6 * sizeof(int));
  }
  else
#endif
  {
    try
    {
      for (const auto& block : blocks)
        if (block.Dense)
          cells.push_back(block.Box);
        else
          cells.insert(
            cells.end(), localCells.begin() + block.Begin, localCells.begin() + block.End);
    }
    catch (...)
    {
      failed = true;
      error = std::current_exception();
    }
    agree(failed);
  }
  profile.Exchange = AMRProfile::Seconds(exchangeBegin);
  profile.ReceivedRecords = cells.size();
  try
  {
    const auto indexBegin = AMRProfile::Clock::now();
    const AMRCellIndex index(cells);
    profile.Selection += AMRProfile::Seconds(indexBegin);
    const auto fixedBytes = (localCells.capacity() + cells.capacity()) * sizeof(AMRCell) +
      blocks.capacity() * sizeof(Block) + index.Nodes.capacity() * sizeof(AMRCellIndex::Node) +
      index.Order.capacity() * sizeof(std::size_t);
    std::vector<std::size_t> candidates;
    for (std::size_t v = 0; v < cache.Entries.size(); ++v)
    {
      auto& entry = cache.Entries[v];
      if (!entry.Enabled)
        continue;
      const auto selectionBegin = AMRProfile::Clock::now();
      entry.Retained.clear();
      for (std::size_t id = starts[v]; id < starts[v + 1]; ++id)
      {
        const auto& box = localCells[id];
        candidates.clear();
        index.Query(box, candidates, profile.Candidates);
        std::vector<AMRCell> remaining{ box };
        bool touched = false;
        int same = 0;
        for (auto at : candidates)
        {
          const auto& other = cells[at];
          if (other.Level == box.Level && ++same > 1)
            throw std::runtime_error("Ambiguous same-level AMR overlap");
          if (other.Level <= box.Level)
            continue;
          touched = true;
          std::vector<AMRCell> next;
          for (auto piece : remaining)
          {
            AMRCell cut;
            if (!AMRIntersection(piece, other, cut))
            {
              next.push_back(piece);
              continue;
            }
            for (int a = 0; a < 3; ++a)
            {
              if (piece.Low[a] < cut.Low[a])
              {
                auto slab = piece;
                slab.High[a] = cut.Low[a];
                next.push_back(slab);
                piece.Low[a] = cut.Low[a];
              }
              if (cut.High[a] < piece.High[a])
              {
                auto slab = piece;
                slab.Low[a] = cut.High[a];
                next.push_back(slab);
                piece.High[a] = cut.High[a];
              }
            }
          }
          profile.WorkingBytes =
            std::max(profile.WorkingBytes,
                     fixedBytes + candidates.capacity() * sizeof(std::size_t) +
                       (remaining.capacity() + next.capacity()) * sizeof(AMRCell));
          remaining = std::move(next);
        }
        if (touched && !remaining.empty())
          throw std::runtime_error("Partial coarse-cell AMR coverage");
        if (!touched)
          entry.Retained.push_back(static_cast<viskores::Id>(id - starts[v]));
      }
      profile.Selection += AMRProfile::Seconds(selectionBegin);
      const auto compactionBegin = AMRProfile::Clock::now();
      const auto source = entry.Field->getDataSet();
      viskores::cont::ArrayHandle<viskores::Vec3f_64> coordinates;
      viskores::cont::ArrayCopy(source.GetCoordinateSystem().GetData(), coordinates);
      const auto xyz = coordinates.ReadPortal();
      std::vector<viskores::Vec3f_64> points;
      std::vector<viskores::Id> connectivity,
        remap(static_cast<std::size_t>(coordinates.GetNumberOfValues()), -1);
      entry.PointIds.clear();
      for (auto cell : entry.Retained)
      {
        viskores::Id ids[8];
        source.GetCellSet().GetCellPointIds(cell, ids);
        for (int corner = 0; corner < 8; ++corner)
        {
          const auto old = ids[corner];
          auto& mapped = remap[static_cast<std::size_t>(old)];
          if (mapped < 0)
          {
            mapped = static_cast<viskores::Id>(points.size());
            points.push_back(xyz.Get(old));
            entry.PointIds.push_back(old);
          }
          connectivity.push_back(mapped);
        }
      }
      profile.WorkingBytes =
        std::max(profile.WorkingBytes,
                 fixedBytes + points.capacity() * sizeof(viskores::Vec3f_64) +
                   (connectivity.capacity() + remap.capacity()) * sizeof(viskores::Id));
      viskores::cont::CellSetSingleType<> topology;
      topology.Fill(static_cast<viskores::Id>(points.size()),
                    viskores::CELL_SHAPE_HEXAHEDRON,
                    8,
                    viskores::cont::make_ArrayHandleMove(std::move(connectivity)));
      entry.Prepared = {};
      entry.Prepared.SetCellSet(topology);
      entry.Prepared.AddCoordinateSystem(viskores::cont::CoordinateSystem(
        "coords", viskores::cont::make_ArrayHandleMove(std::move(points))));
      RefreshAMRScalars(entry, profile);
      profile.Compaction += AMRProfile::Seconds(compactionBegin);
    }
  }
  catch (...)
  {
    failed = true;
    error = std::current_exception();
  }
  agree(failed);
  return finish();
}

// Bounds and explicit spacing must be independent of rank ownership. Zero
// denotes automatic spacing; mixing automatic and explicit modes is rejected.
void VolumeSamplingBounds(const std::vector<InstancedVolume>& volumes,
                          double* lower,
                          double* upper,
                          float& minStep,
                          float& maxStep,
                          const std::vector<viskores::cont::DataSet>& prepared)
{
  for (std::size_t index = 0; index < volumes.size(); ++index)
  {
    const auto& item = volumes[index];
    const bool replaced = prepared[index].GetNumberOfCoordinateSystems() != 0;
    if (replaced && prepared[index].GetNumberOfCells() == 0)
      continue;
    const auto* volume = dynamic_cast<const TransferFunction1D*>(item.first);
    if (!volume)
      throw std::runtime_error("MPI volume rendering requires transferFunction1D volumes");
    const float requested = volume->sampleDistanceOverride();
    if (!std::isfinite(requested))
      throw std::runtime_error("Nonfinite volume sample distance");
    const float step = std::max(requested, 0.f);
    minStep = std::min(minStep, step);
    maxStep = std::max(maxStep, step);
    const auto bounds = item.second
      ? item.second->transformBounds(replaced ? prepared[index].GetCoordinateSystem().GetBounds()
                                              : volume->bounds())
      : (replaced ? prepared[index].GetCoordinateSystem().GetBounds() : volume->bounds());
    for (int c = 0; c < 3; ++c)
    {
      lower[c] = std::min(lower[c], bounds.MinCorner()[c]);
      upper[c] = std::max(upper[c], bounds.MaxCorner()[c]);
    }
  }
}

float SharedVolumeStep(const double* lower, const double* upper, float minStep, float maxStep)
{
  if (minStep != maxStep)
    throw std::runtime_error(
      "Volumes require matching explicit sample distances or all automatic spacing");
  double diagonal = 0.;
  for (int c = 0; c < 3; ++c)
    diagonal += (upper[c] - lower[c]) * (upper[c] - lower[c]);
  const float step = maxStep > 0.f ? maxStep : static_cast<float>(std::sqrt(diagonal) / 200.);
  if (!(step > 0.f) || !std::isfinite(step))
    throw std::runtime_error("Invalid shared volume sampling bounds or spacing");
  return step;
}


using VolumePartials = std::vector<viskores::rendering::raytracing::PartialComposite<float>>;

VolumePartials TraceVolumeSegments(const std::vector<InstancedVolume>& volumes,
                                   viskores::rendering::CanvasRayTracer& canvas,
                                   const viskores::rendering::Camera& camera,
                                   float step,
                                   const std::vector<viskores::cont::DataSet>& prepared)
{
  const auto pixels = canvas.GetColorBuffer().GetNumberOfValues();
  if (!pixels)
    return {};
  VolumePartials segments;
  viskores::rendering::CanvasRayTracer local(canvas.GetWidth(), canvas.GetHeight());
  viskores::cont::Invoker invoke;
  const viskores::cont::ArrayHandleIndex indices(pixels);
  for (std::size_t index = 0; index < volumes.size(); ++index)
  {
    const auto& item = volumes[index];
    const auto* effective =
      prepared[index].GetNumberOfCoordinateSystems() ? &prepared[index] : nullptr;
    if (effective && effective->GetNumberOfCells() == 0)
      continue;
    const auto* volume = static_cast<const TransferFunction1D*>(item.first);
    const float requested = volume->sampleDistanceOverride();
    const float distance = requested > 0.f ? requested : step;
    if (effective || !volume->isStructured())
    {
      auto partials =
        volume->renderUnstructuredSegments(canvas, camera, item.second, distance, effective);
      segments.insert(segments.end(), partials.begin(), partials.end());
      continue;
    }
    local.Clear();
    viskores::cont::ArrayCopy(canvas.GetDepthBuffer(), local.GetDepthBuffer());
    viskores::rendering::raytracing::PartialComposite<float> partial;
    volume->renderSegment(local, camera, item.second, distance, partial.Distances);
    viskores::cont::ArrayCopy(indices, partial.PixelIds);
    viskores::cont::ArrayCopy(local.GetDistancesToCamera(), partial.EntryDistances);
    partial.Buffer = viskores::rendering::raytracing::ChannelBuffer<float>(4, pixels);
    auto colors = viskores::cont::make_ArrayHandleGroupVec<4>(partial.Buffer.Buffer);
    viskores::cont::ArrayCopy(local.GetColorBuffer(), colors);
    segments.push_back(partial);
  }
  return segments;
}

void RenderVolumes(const std::vector<InstancedVolume>& volumes,
                   viskores::rendering::CanvasRayTracer& canvas,
                   const viskores::rendering::Camera& camera,
                   AMRCoverageCache& cache)
{
  if (volumes.empty())
  {
    cache.Ready = false;
    cache.Entries.clear();
    return;
  }
  double lower[3] = { INFINITY, INFINITY, INFINITY },
         upper[3] = { -INFINITY, -INFINITY, -INFINITY };
  float minStep = INFINITY, maxStep = -INFINITY;
  const auto prepared = PrepareAMR(volumes, cache);
  VolumeSamplingBounds(volumes, lower, upper, minStep, maxStep, prepared);
  const float step = SharedVolumeStep(lower, upper, 0.f, 0.f);
  const auto pixels = canvas.GetColorBuffer().GetNumberOfValues();
  if (!pixels)
    return;
  const auto traceBegin = AMRProfile::Clock::now();
  auto segments = TraceVolumeSegments(volumes, canvas, camera, step, prepared);
  const double traceSeconds = AMRProfile::Seconds(traceBegin);
  const auto compositeBegin = AMRProfile::Clock::now();
  viskores::cont::Invoker invoke;
  const viskores::cont::ArrayHandleIndex indices(pixels);
  if (segments.empty())
  {
    if (cache.Ready)
      LogVolumePhases(traceSeconds, 0., 0., 0);
    return;
  }
  viskores::cont::ArrayHandle<VolumeFragment> fragments;
  const auto count = static_cast<viskores::Id>(segments.size());
  if (count > std::numeric_limits<viskores::Id>::max() / pixels)
    throw std::runtime_error("Volume fragment count overflow");
  invoke(
    InitializeVolumeFragments(pixels), viskores::cont::ArrayHandleIndex(pixels * count), fragments);
  for (std::size_t i = 0; i < segments.size(); ++i)
    invoke(StoreVolumeFragments(static_cast<viskores::Id>(i) * pixels),
           segments[i].PixelIds,
           segments[i].EntryDistances,
           viskores::cont::make_ArrayHandleGroupVec<4>(segments[i].Buffer.Buffer),
           fragments);
  viskores::cont::Algorithm::Sort(fragments, FragmentLess{});
  invoke(CompositeVolumeFragments(count),
         indices,
         fragments,
         canvas.GetColorBuffer(),
         canvas.GetDistancesToCamera());
  if (cache.Ready)
    LogVolumePhases(traceSeconds,
                    0.,
                    AMRProfile::Seconds(compositeBegin),
                    static_cast<std::size_t>(fragments.GetNumberOfValues()) *
                      sizeof(VolumeFragment));
}
}

constexpr float toneMap(viskores::Float32 v)
{
  return std::pow(v, 1.f / 2.2f);
}

constexpr uint32_t cvt_uint32(const viskores::Float32& f)
{
  return static_cast<uint32_t>(255.f * std::clamp(f, 0.f, 1.f));
}

constexpr uint32_t cvt_uint32(const viskores::Vec4f_32& v)
{
  return (cvt_uint32(v[0]) << 0) | (cvt_uint32(v[1]) << 8) | (cvt_uint32(v[2]) << 16) |
    (cvt_uint32(v[3]) << 24);
}

constexpr uint32_t cvt_uint32_srgb(const viskores::Vec4f_32& v)
{
  return cvt_uint32(viskores::Vec4f_32(toneMap(v[0]), toneMap(v[1]), toneMap(v[2]), v[3]));
}

class ConvertToRGBA : public viskores::worklet::WorkletMapField
{
public:
  using ControlSignature = void(FieldIn inputArray, FieldOut outputArray);
  using ExecutionSignature = void(_1, _2);
  using InputDomain = _1;

  template <typename InFieldType, typename OutFieldType>
  VISKORES_EXEC void operator()(const InFieldType& inField, OutFieldType& outField) const
  {
    outField = cvt_uint32(inField);
  }
};

class ConvertToSRGBA : public viskores::worklet::WorkletMapField
{
public:
  using ControlSignature = void(FieldIn inputArray, FieldOut outputArray);
  using ExecutionSignature = void(_1, _2);
  using InputDomain = _1;

  template <typename InFieldType, typename OutFieldType>
  VISKORES_EXEC void operator()(const InFieldType& inField, OutFieldType& outField) const
  {
    outField = cvt_uint32_srgb(inField);
  }

  //  private:
  //   viskores::Float32 Exponent = 1.1f / 2.2f;
};

// Helper functions ///////////////////////////////////////////////////////////

template <typename R, typename TASK_T>
static std::future<R> async(TASK_T&& fcn)
{
  auto task = std::packaged_task<R()>(std::forward<TASK_T>(fcn));
  auto future = task.get_future();
  std::thread([task = std::move(task)]() mutable { task(); }).detach();
  return future;
}

template <typename R>
static bool is_ready(const std::future<R>& f)
{
  return !f.valid() || f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

// Frame definitions //////////////////////////////////////////////////////////

#ifdef VISKORES_ENABLE_MPI
const void* Frame::captureMPICommunicator(const void* pointer)
{
  this->m_parameterCommunicator = pointer ? *static_cast<const MPI_Comm*>(pointer) : MPI_COMM_WORLD;
  ++this->m_parameterCommunicatorRevision;
  // Helium compares VOID_POINTER values by address, which stays the same here.
  this->markParameterChanged();
  return &this->m_parameterCommunicator;
}

bool Frame::prepareMPICommunicator()
{
  if (!ViskoresDeviceGlobalState::mpiCallsAllowed())
  {
    this->m_mpiError = true;
    reportMessage(ANARI_SEVERITY_ERROR, "MPI frames require active MPI on a permitted thread");
    return false;
  }
  const bool standardMode = this->deviceState()->mpiDevice;
  if (this->m_communicator == MPI_COMM_NULL || (standardMode && this->m_communicatorDirty))
  {
    if (this->m_requestedCommunicator == MPI_COMM_NULL)
    {
      this->m_mpiError = true;
      reportMessage(ANARI_SEVERITY_ERROR, "An MPI frame requires a non-null communicator");
      return false;
    }
    int intercommunicator = 0;
    MPI_Comm_test_inter(this->m_requestedCommunicator, &intercommunicator);
    if (intercommunicator)
    {
      this->m_mpiError = true;
      reportMessage(ANARI_SEVERITY_ERROR, "MPI frames require an intracommunicator");
      return false;
    }
    if (standardMode)
    {
      // Membership checks are local: never enter a collective on absent ranks.
      MPI_Group frameGroup, deviceGroup, commonGroup;
      MPI_Comm_group(this->m_requestedCommunicator, &frameGroup);
      MPI_Comm_group(*static_cast<MPI_Comm*>(this->deviceState()->mpiCommunicator()), &deviceGroup);
      int size = 0, commonSize = 0;
      MPI_Group_size(frameGroup, &size);
      MPI_Group_intersection(frameGroup, deviceGroup, &commonGroup);
      MPI_Group_size(commonGroup, &commonSize);
      MPI_Group_free(&commonGroup);
      MPI_Group_free(&frameGroup);
      MPI_Group_free(&deviceGroup);
      if (commonSize != size)
      {
        this->m_mpiError = true;
        reportMessage(ANARI_SEVERITY_ERROR,
                      "Frame communicator must be contained in the device communicator");
        return false;
      }
    }
    MPI_Comm replacement = MPI_COMM_NULL;
    if (MPI_Comm_dup(this->m_requestedCommunicator, &replacement) != MPI_SUCCESS)
    {
      this->m_mpiError = true;
      return false;
    }
    if (this->m_communicator != MPI_COMM_NULL)
      MPI_Comm_free(&this->m_communicator);
    this->m_communicator = replacement;
    this->m_originalCommunicator = this->m_requestedCommunicator;
    this->m_communicatorDirty = false;
    this->m_amrCache->Ready = false;
  }
  return true;
}

namespace
{
constexpr int PixelRecordComponents = 6;
constexpr std::size_t OpaqueDepth = 4;
const std::array<float, PixelRecordComponents> OpaqueMiss{
  { 0.f, 0.f, 0.f, 0.f, viskores::Infinity32(), 1.001f }
};

struct SparsePixelRecords
{
  std::vector<int> Pixels;
  std::vector<float> Values;

  std::size_t Bytes() const
  {
    return this->Pixels.capacity() * sizeof(int) + this->Values.capacity() * sizeof(float);
  }
};

bool MPIRanksReady(MPI_Comm comm, bool ready)
{
  const int local = ready ? 1 : 0;
  int allReady = 0;
  return MPI_Allreduce(&local, &allReady, 1, MPI_INT, MPI_MIN, comm) == MPI_SUCCESS &&
    allReady == 1;
}

std::size_t PixelRecordOffsets(const std::vector<int>& counts, std::vector<int>& offsets)
{
  offsets.resize(counts.size());
  int total = 0;
  for (std::size_t i = 0; i < counts.size(); ++i)
  {
    if (counts[i] > INT_MAX / PixelRecordComponents - total)
      throw std::runtime_error("Sparse pixel exchange exceeds MPI displacement limits");
    offsets[i] = total;
    total += counts[i];
  }
  return static_cast<std::size_t>(total);
}

std::vector<float> CompositeOpaqueTile(const SparsePixelRecords& hits, int begin, int end)
{
  std::vector<float> tile(static_cast<std::size_t>(end - begin) * PixelRecordComponents);
  for (std::size_t i = 0; i < tile.size(); i += PixelRecordComponents)
    std::copy(OpaqueMiss.begin(), OpaqueMiss.end(), tile.data() + i);

  // Alltoallv stores each source's contribution in communicator rank order.
  // Strict comparison keeps the lowest communicator rank for equal depths.
  for (std::size_t i = 0; i < hits.Pixels.size(); ++i)
  {
    float* pixel =
      tile.data() + static_cast<std::size_t>(hits.Pixels[i] - begin) * PixelRecordComponents;
    const float* candidate = hits.Values.data() + i * PixelRecordComponents;
    if (candidate[OpaqueDepth] < pixel[OpaqueDepth])
      std::copy_n(candidate, PixelRecordComponents, pixel);
  }
  return tile;
}

bool ExchangePixelRecords(MPI_Comm comm,
                          const std::vector<int>& sendCounts,
                          const SparsePixelRecords& local,
                          SparsePixelRecords& received)
{
  const auto tiles = sendCounts.size();
  std::vector<int> sendOffsets, receiveCounts, receiveOffsets, valueCounts;
  bool ready = true;
  try
  {
    PixelRecordOffsets(sendCounts, sendOffsets);
    receiveCounts.resize(tiles);
    valueCounts = sendCounts;
    for (auto& count : valueCounts)
      count *= PixelRecordComponents;
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  ready = MPI_Alltoall(sendCounts.data(), 1, MPI_INT, receiveCounts.data(), 1, MPI_INT, comm) ==
    MPI_SUCCESS;
  try
  {
    if (ready)
    {
      const auto total = PixelRecordOffsets(receiveCounts, receiveOffsets);
      received.Pixels.resize(total);
      received.Values.resize(total * PixelRecordComponents);
    }
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  ready = MPI_Alltoallv(local.Pixels.data(),
                        sendCounts.data(),
                        sendOffsets.data(),
                        MPI_INT,
                        received.Pixels.data(),
                        receiveCounts.data(),
                        receiveOffsets.data(),
                        MPI_INT,
                        comm) == MPI_SUCCESS;
  if (!MPIRanksReady(comm, ready))
    return false;

  // Reuse receive counts and offsets after the index exchange. The offset
  // limits above also guarantee that scaling the counts to floats is safe.
  for (std::size_t i = 0; i < tiles; ++i)
  {
    sendOffsets[i] *= PixelRecordComponents;
    receiveCounts[i] *= PixelRecordComponents;
    receiveOffsets[i] *= PixelRecordComponents;
  }

  ready = MPI_Alltoallv(local.Values.data(),
                        valueCounts.data(),
                        sendOffsets.data(),
                        MPI_FLOAT,
                        received.Values.data(),
                        receiveCounts.data(),
                        receiveOffsets.data(),
                        MPI_FLOAT,
                        comm) == MPI_SUCCESS;
  return MPIRanksReady(comm, ready);
}

std::vector<int> PixelTileBoundaries(int pixels, int ranks)
{
  std::vector<int> boundaries(static_cast<std::size_t>(ranks) + 1);
  for (std::size_t i = 0; i < boundaries.size(); ++i)
    boundaries[i] =
      static_cast<int>((static_cast<std::uint64_t>(pixels) * i) / static_cast<unsigned int>(ranks));
  return boundaries;
}

bool CollectPixelTiles(MPI_Comm comm,
                       int rank,
                       const std::vector<int>& boundaries,
                       int components,
                       const std::vector<float>& tile,
                       std::vector<float>& image)
{
  std::vector<int> counts, offsets;
  bool ready = true;
  try
  {
    if (rank == 0)
    {
      image.resize(static_cast<std::size_t>(boundaries.back()) * components);
      counts.resize(boundaries.size() - 1);
      offsets.resize(counts.size());
      for (std::size_t i = 0; i < counts.size(); ++i)
      {
        counts[i] = (boundaries[i + 1] - boundaries[i]) * components;
        offsets[i] = boundaries[i] * components;
      }
    }
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  ready = MPI_Gatherv(tile.data(),
                      static_cast<int>(tile.size()),
                      MPI_FLOAT,
                      image.data(),
                      counts.data(),
                      offsets.data(),
                      MPI_FLOAT,
                      0,
                      comm) == MPI_SUCCESS;
  return MPIRanksReady(comm, ready);
}

bool DistributeOpaqueHits(MPI_Comm comm,
                          int rank,
                          const std::vector<int>& boundaries,
                          const std::vector<int>& sendCounts,
                          const SparsePixelRecords& local,
                          std::vector<float>& image)
{
  SparsePixelRecords received;
  if (!ExchangePixelRecords(comm, sendCounts, local, received))
    return false;

  const auto ownTile = static_cast<std::size_t>(rank);
  std::vector<float> tile;
  bool ready = true;
  try
  {
    tile = CompositeOpaqueTile(received, boundaries[ownTile], boundaries[ownTile + 1]);
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  // Only final pixels are collected on the communicator root.
  received = {};
  return CollectPixelTiles(comm, rank, boundaries, PixelRecordComponents, tile, image);
}

bool CheckOpaqueGatherReference(MPI_Comm comm,
                                int rank,
                                int ranks,
                                int pixels,
                                const SparsePixelRecords& hits,
                                const std::vector<float>& image)
{
  std::vector<float> send, gathered;
  bool ready = true;
  try
  {
    send = CompositeOpaqueTile(hits, 0, pixels);
    if (rank == 0)
    {
      if (send.size() > gathered.max_size() / static_cast<std::size_t>(ranks))
        throw std::runtime_error("Opaque reference image exceeds storage limits");
      gathered.resize(send.size() * static_cast<std::size_t>(ranks));
    }
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  ready = MPI_Gather(send.data(),
                     static_cast<int>(send.size()),
                     MPI_FLOAT,
                     gathered.data(),
                     static_cast<int>(send.size()),
                     MPI_FLOAT,
                     0,
                     comm) == MPI_SUCCESS;
  if (ready && rank == 0)
  {
    for (std::size_t i = 0; i < send.size(); i += PixelRecordComponents)
    {
      const float* nearest = OpaqueMiss.data();
      for (int source = 0; source < ranks; ++source)
      {
        const float* candidate =
          gathered.data() + static_cast<std::size_t>(source) * send.size() + i;
        if (candidate[OpaqueDepth] < nearest[OpaqueDepth])
          nearest = candidate;
      }
      ready =
        ready && std::memcmp(image.data() + i, nearest, PixelRecordComponents * sizeof(float)) == 0;
    }
  }
  return MPIRanksReady(comm, ready);
}
constexpr int VolumeTileComponents = 5;

bool CompositeVolumeTile(const SparsePixelRecords& intervals,
                         int begin,
                         int end,
                         std::vector<float>& tile)
{
  std::vector<std::size_t> order(intervals.Pixels.size());
  std::iota(order.begin(), order.end(), std::size_t(0));
  std::stable_sort(order.begin(),
                   order.end(),
                   [&](std::size_t a, std::size_t b)
                   {
                     if (intervals.Pixels[a] != intervals.Pixels[b])
                       return intervals.Pixels[a] < intervals.Pixels[b];
                     return intervals.Values[PixelRecordComponents * a + 4] <
                       intervals.Values[PixelRecordComponents * b + 4];
                   });
  tile.resize(static_cast<std::size_t>(end - begin) * VolumeTileComponents);
  std::size_t next = 0;
  for (int pixel = begin; pixel < end; ++pixel)
  {
    viskores::Vec4f_32 color(0.f);
    float depth = viskores::Infinity32();
    float previousExit = -INFINITY;
    while (next < order.size() && intervals.Pixels[order[next]] == pixel)
    {
      const auto* record = intervals.Values.data() + PixelRecordComponents * order[next++];
      const float entry = record[4], exit = record[5];
      if (exit > entry)
      {
        if (entry < previousExit - 4.e-6f * std::max(1.f, std::abs(entry)))
          return false;
        previousExit = std::max(previousExit, exit);
      }
      depth = std::min(depth, entry);
      const viskores::Vec4f_32 partial(record[0], record[1], record[2], record[3]);
      color += partial * (1.f - color[3]);
    }
    auto* result = tile.data() + static_cast<std::size_t>(pixel - begin) * VolumeTileComponents;
    for (int c = 0; c < 4; ++c)
      result[c] = color[c];
    result[4] = depth;
  }
  return next == order.size();
}

bool GatherVolumeReference(MPI_Comm comm,
                           int rank,
                           int ranks,
                           int pixels,
                           const SparsePixelRecords& local,
                           std::vector<float>& reference)
{
  SparsePixelRecords gathered;
  std::vector<int> counts, offsets;
  bool ready = true;
  try
  {
    if (rank == 0)
      counts.resize(ranks);
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  const int localCount = static_cast<int>(local.Pixels.size());
  ready = MPI_Gather(&localCount, 1, MPI_INT, counts.data(), 1, MPI_INT, 0, comm) == MPI_SUCCESS;
  try
  {
    if (ready && rank == 0)
    {
      const auto total = PixelRecordOffsets(counts, offsets);
      gathered.Pixels.resize(total);
      gathered.Values.resize(total * PixelRecordComponents);
    }
  }
  catch (...)
  {
    ready = false;
  }
  if (!MPIRanksReady(comm, ready))
    return false;

  ready = MPI_Gatherv(local.Pixels.data(),
                      localCount,
                      MPI_INT,
                      gathered.Pixels.data(),
                      counts.data(),
                      offsets.data(),
                      MPI_INT,
                      0,
                      comm) == MPI_SUCCESS;
  if (!MPIRanksReady(comm, ready))
    return false;

  for (std::size_t i = 0; i < counts.size(); ++i)
  {
    counts[i] *= PixelRecordComponents;
    offsets[i] *= PixelRecordComponents;
  }
  ready = MPI_Gatherv(local.Values.data(),
                      static_cast<int>(local.Values.size()),
                      MPI_FLOAT,
                      gathered.Values.data(),
                      counts.data(),
                      offsets.data(),
                      MPI_FLOAT,
                      0,
                      comm) == MPI_SUCCESS;
  try
  {
    if (ready && rank == 0)
      ready = CompositeVolumeTile(gathered, 0, pixels, reference);
  }
  catch (...)
  {
    ready = false;
  }
  return MPIRanksReady(comm, ready);
}

} // namespace

bool Frame::compositeOpaqueMPI(bool localError)
{
  if (!this->prepareMPICommunicator())
    return false;
  const auto comm = this->m_communicator;
  localError = localError || this->m_mpiOptOut ||
    this->m_originalCommunicator != this->m_requestedCommunicator;
  int ranks = 1;
  MPI_Comm_rank(comm, &this->m_mpiRank);
  MPI_Comm_size(comm, &ranks);
  const bool checkReference = std::getenv("VISKORES_TEST_ANARI_OPAQUE_REFERENCE") != nullptr;

  // Agree on image layout and the optional test reference before any payload.
  unsigned long long parameters[] = { this->m_frameData.size[0],
                                      this->m_frameData.size[1],
                                      static_cast<unsigned long long>(this->m_colorType),
                                      static_cast<unsigned long long>(this->m_depthType),
                                      this->deviceState()->mpiDevice ? this->m_distributedId : 0,
                                      this->deviceState()->mpiDevice && this->m_world
                                        ? this->m_world->distributedId()
                                        : 0,
                                      checkReference ? 1ull : 0ull };
  unsigned long long low[7]{}, high[7]{};
  const int minResult = MPI_Allreduce(parameters, low, 7, MPI_UNSIGNED_LONG_LONG, MPI_MIN, comm);
  const int maxResult = MPI_Allreduce(parameters, high, 7, MPI_UNSIGNED_LONG_LONG, MPI_MAX, comm);
  localError = localError || minResult != MPI_SUCCESS || maxResult != MPI_SUCCESS;
  for (int i = 0; i < 7; ++i)
    localError = localError || low[i] != high[i];

  const auto pixelCount =
    static_cast<std::uint64_t>(this->m_frameData.size[0]) * this->m_frameData.size[1];
  localError = localError ||
    pixelCount > static_cast<std::uint64_t>(INT_MAX / PixelRecordComponents) ||
    this->m_primIdType != ANARI_UNKNOWN || this->m_objIdType != ANARI_UNKNOWN ||
    this->m_instIdType != ANARI_UNKNOWN;
  const int pixels = localError ? 0 : static_cast<int>(pixelCount);
  SparsePixelRecords local;
  std::vector<int> tileBoundaries, sendCounts;
  std::vector<float> image;
  try
  {
    if (!localError)
    {
      tileBoundaries = PixelTileBoundaries(pixels, ranks);
      sendCounts.resize(ranks);

      const auto colors = this->Canvas.GetColorBuffer().ReadPortal();
      const auto depths = this->Canvas.GetDistancesToCamera().ReadPortal();
      const auto projected = this->Canvas.GetDepthBuffer().ReadPortal();
      for (std::size_t tile = 0; tile < sendCounts.size(); ++tile)
      {
        for (int i = tileBoundaries[tile]; i < tileBoundaries[tile + 1]; ++i)
        {
          const float depth = depths.Get(i);
          if (!std::isfinite(depth) || depth < 0.f)
            continue;
          const auto color = colors.Get(i);
          localError = localError || std::abs(color[3] - 1.f) > 1.e-6f;
          for (int c = 0; c < 4; ++c)
            localError = localError || !std::isfinite(color[c]);
          ++sendCounts[tile];
          local.Pixels.push_back(i);
          local.Values.insert(local.Values.end(),
                              { color[0], color[1], color[2], color[3], depth, projected.Get(i) });
        }
      }

      if (ranks == 1 && !localError)
        image = CompositeOpaqueTile(local, 0, pixels);
    }
  }
  catch (...)
  {
    localError = true;
  }

  bool ready = MPIRanksReady(comm, !localError);
  if (ready && ranks > 1)
    ready = DistributeOpaqueHits(comm, this->m_mpiRank, tileBoundaries, sendCounts, local, image);
  if (ready && checkReference)
  {
    ready = CheckOpaqueGatherReference(comm, this->m_mpiRank, ranks, pixels, local, image);
    if (!ready)
      reportMessage(ANARI_SEVERITY_ERROR, "Opaque MPI gather reference comparison failed");
  }

  if (ready)
  {
    try
    {
      if (this->m_mpiRank == 0)
      {
        auto colors = this->Canvas.GetColorBuffer().WritePortal();
        auto depths = this->Canvas.GetDistancesToCamera().WritePortal();
        auto projected = this->Canvas.GetDepthBuffer().WritePortal();
        for (int i = 0; i < pixels; ++i)
        {
          const auto* pixel = image.data() + static_cast<std::size_t>(i) * PixelRecordComponents;
          colors.Set(i, { pixel[0], pixel[1], pixel[2], pixel[3] });
          depths.Set(i, pixel[OpaqueDepth]);
          projected.Set(i, pixel[5]);
        }
      }
    }
    catch (...)
    {
      localError = true;
    }
    ready = MPIRanksReady(comm, !localError);
  }
  this->m_mpiError = !ready;
  if (this->m_mpiError)
    reportMessage(ANARI_SEVERITY_ERROR,
                  "Collective opaque MPI frame rejected: local failure, unsupported content, or "
                  "mismatched channels/size");
  return ready;
}
bool Frame::compositeVolumesMPI(const std::vector<InstancedVolume>& volumes)
{
  auto agree = [this](bool failed)
  {
    int error = failed ? 1 : 0, global = 0;
    MPI_Allreduce(&error, &global, 1, MPI_INT, MPI_MAX, this->m_communicator);
    this->m_mpiError = global != 0;
    if (global)
      reportMessage(ANARI_SEVERITY_ERROR,
                    "Collective MPI volume frame rejected: invalid sampling, overlapping "
                    "intervals, or local failure");
    return global == 0;
  };
  const auto comm = this->m_communicator;
  const int rank = this->m_mpiRank;
  const bool checkReference = std::getenv("VISKORES_TEST_ANARI_VOLUME_REFERENCE") != nullptr;
  const int localState[] = { volumes.empty() ? 0 : 1,
                             checkReference ? 1 : 0,
                             checkReference ? 0 : 1 };
  int globalState[3]{};
  const int stateResult = MPI_Allreduce(localState, globalState, 3, MPI_INT, MPI_MAX, comm);
  if (!agree(stateResult != MPI_SUCCESS || (globalState[1] && globalState[2])))
    return false;
  if (!globalState[0])
  {
    this->m_amrCache->Ready = false;
    this->m_amrCache->Entries.clear();
    return true;
  }
  bool failed = false;
  double lower[3] = { INFINITY, INFINITY, INFINITY },
         upper[3] = { -INFINITY, -INFINITY, -INFINITY };
  double globalLower[3], globalUpper[3];
  float minStep = INFINITY, maxStep = -INFINITY, globalMinStep, globalMaxStep;
  std::vector<viskores::cont::DataSet> prepared;
  try
  {
    prepared = PrepareAMR(volumes, *this->m_amrCache, this->m_communicator);
    VolumeSamplingBounds(volumes, lower, upper, minStep, maxStep, prepared);
  }
  catch (const std::exception& error)
  {
    failed = true;
    reportMessage(ANARI_SEVERITY_ERROR, "MPI volume input rejected: %s", error.what());
  }
  catch (...)
  {
    failed = true;
  }
  MPI_Allreduce(lower, globalLower, 3, MPI_DOUBLE, MPI_MIN, this->m_communicator);
  MPI_Allreduce(upper, globalUpper, 3, MPI_DOUBLE, MPI_MAX, this->m_communicator);
  MPI_Allreduce(&minStep, &globalMinStep, 1, MPI_FLOAT, MPI_MIN, this->m_communicator);
  MPI_Allreduce(&maxStep, &globalMaxStep, 1, MPI_FLOAT, MPI_MAX, this->m_communicator);
  int ranks = 1;
  MPI_Comm_size(this->m_communicator, &ranks);
  const auto pixels =
    static_cast<std::size_t>(this->m_frameData.size[0]) * this->m_frameData.size[1];
  float step = 0.f;
  std::vector<float> projected;
  SparsePixelRecords intervals;
  std::unique_ptr<viskores::rendering::CanvasRayTracer> local;
  try
  {
    step = SharedVolumeStep(globalLower, globalUpper, globalMinStep, globalMaxStep);
    projected.resize(pixels);
    local.reset(
      new viskores::rendering::CanvasRayTracer(this->Canvas.GetWidth(), this->Canvas.GetHeight()));
    if (this->m_mpiRank == 0)
    {
      const auto depth = this->Canvas.GetDepthBuffer().ReadPortal();
      for (std::size_t i = 0; i < pixels; ++i)
        projected[i] = depth.Get(static_cast<viskores::Id>(i));
    }
  }
  catch (...)
  {
    failed = true;
  }
  if (!agree(failed))
    return false;
  double traceSeconds = 0., exchangeSeconds = 0.;
  auto exchangeBegin = AMRProfile::Clock::now();
  // The winning global opaque surface limits every local volume integration.
  MPI_Bcast(projected.data(), static_cast<int>(pixels), MPI_FLOAT, 0, this->m_communicator);
  exchangeSeconds += AMRProfile::Seconds(exchangeBegin);
  try
  {
    local->Clear();
    {
      auto depth = local->GetDepthBuffer().WritePortal();
      for (std::size_t i = 0; i < pixels; ++i)
        depth.Set(static_cast<viskores::Id>(i), projected[i]);
    }
    const auto camera = this->m_camera->camera(this->m_world->bounds());
    const auto traceBegin = AMRProfile::Clock::now();
    const auto segments = TraceVolumeSegments(volumes, *local, camera, step, prepared);
    traceSeconds = AMRProfile::Seconds(traceBegin);
    exchangeBegin = AMRProfile::Clock::now();
    for (const auto& segment : segments)
    {
      const auto size = segment.PixelIds.GetNumberOfValues();
      if (segment.EntryDistances.GetNumberOfValues() != size ||
          segment.Distances.GetNumberOfValues() != size || segment.Buffer.GetSize() != size ||
          segment.Buffer.GetNumChannels() != 4)
        throw std::runtime_error("Malformed MPI volume interval buffers");
      const auto ids = segment.PixelIds.ReadPortal();
      const auto entries = segment.EntryDistances.ReadPortal(),
                 ends = segment.Distances.ReadPortal();
      const auto colors = segment.Buffer.Buffer.ReadPortal();
      for (viskores::Id i = 0; i < size; ++i)
      {
        const auto entry = entries.Get(i), end = ends.Get(i);
        if (!std::isfinite(entry))
          continue;
        const auto pixel = ids.Get(i);
        if (pixel < 0 || static_cast<std::size_t>(pixel) >= pixels || !std::isfinite(end) ||
            end < entry)
          throw std::runtime_error("Invalid MPI volume interval");
        if (intervals.Pixels.size() >= static_cast<std::size_t>(INT_MAX / PixelRecordComponents))
          throw std::runtime_error("MPI volume record count exceeds collective integer limits");
        intervals.Pixels.push_back(static_cast<int>(pixel));
        for (int c = 0; c < 4; ++c)
        {
          const auto value = colors.Get(4 * i + c);
          if (!std::isfinite(value))
            throw std::runtime_error("Nonfinite MPI volume color");
          intervals.Values.push_back(value);
        }
        intervals.Values.push_back(entry);
        intervals.Values.push_back(end);
      }
    }
  }
  catch (const std::exception& error)
  {
    failed = true;
    reportMessage(ANARI_SEVERITY_ERROR, "MPI volume preparation failed: %s", error.what());
  }
  catch (...)
  {
    failed = true;
  }
  if (!agree(failed))
    return false;
  const auto projectedBytes = projected.capacity() * sizeof(float);
  auto workingBytes = projectedBytes + intervals.Bytes();
  local.reset();
  std::vector<float>().swap(projected);
  const auto imagePixels = static_cast<int>(pixels); // Opaque composition checked the MPI limit.
  std::vector<int> boundaries, counts;
  SparsePixelRecords outgoing, received;
  const auto owner = [pixels, ranks](int pixel)
  {
    // Invert floor(pixels * rank / ranks), including uneven and empty tiles.
    return static_cast<std::size_t>(
      ((static_cast<std::uint64_t>(pixel) + 1) * static_cast<unsigned int>(ranks) - 1) / pixels);
  };
  if (ranks > 1)
  {
    try
    {
      boundaries = PixelTileBoundaries(imagePixels, ranks);
      counts.resize(ranks);
      for (int pixel : intervals.Pixels)
        ++counts[owner(pixel)];

      std::vector<int> cursor;
      const auto size = PixelRecordOffsets(counts, cursor);
      outgoing.Pixels.resize(size);
      outgoing.Values.resize(size * PixelRecordComponents);
      for (std::size_t i = 0; i < size; ++i)
      {
        const int pixel = intervals.Pixels[i];
        const auto at = static_cast<std::size_t>(cursor[owner(pixel)]++);
        outgoing.Pixels[at] = pixel;
        std::copy_n(intervals.Values.data() + i * PixelRecordComponents,
                    PixelRecordComponents,
                    outgoing.Values.data() + at * PixelRecordComponents);
      }
    }
    catch (...)
    {
      failed = true;
    }
    if (!agree(failed))
      return false;
    workingBytes = std::max(workingBytes, intervals.Bytes() + outgoing.Bytes());
    if (!checkReference)
      intervals = {};
    if (!ExchangePixelRecords(comm, counts, outgoing, received))
      return agree(true);
    workingBytes = std::max(workingBytes, intervals.Bytes() + outgoing.Bytes() + received.Bytes());
    outgoing = {};
  }
  exchangeSeconds += AMRProfile::Seconds(exchangeBegin);

  const auto compositeBegin = AMRProfile::Clock::now();
  std::vector<float> tile;
  const auto ownTile = static_cast<std::size_t>(rank);
  try
  {
    const auto& owned = ranks == 1 ? intervals : received;
    failed = !CompositeVolumeTile(owned,
                                  ranks == 1 ? 0 : boundaries[ownTile],
                                  ranks == 1 ? imagePixels : boundaries[ownTile + 1],
                                  tile);
    workingBytes = std::max(workingBytes,
                            intervals.Bytes() + received.Bytes() + tile.capacity() * sizeof(float) +
                              owned.Pixels.size() * sizeof(std::size_t));
  }
  catch (...)
  {
    failed = true;
  }
  if (!agree(failed))
    return false;
  received = {};
  const double sortAndBlendSeconds = AMRProfile::Seconds(compositeBegin);

  exchangeBegin = AMRProfile::Clock::now();
  std::vector<float> image;
  if (ranks == 1)
    image = std::move(tile);
  else if (!CollectPixelTiles(comm, rank, boundaries, VolumeTileComponents, tile, image))
    return agree(true);
  workingBytes = std::max(workingBytes,
                          intervals.Bytes() + (tile.capacity() + image.capacity()) * sizeof(float));
  exchangeSeconds += AMRProfile::Seconds(exchangeBegin);

  if (checkReference)
  {
    std::vector<float> reference;
    if (!GatherVolumeReference(comm, rank, ranks, imagePixels, intervals, reference))
      return agree(true);
    const bool matches = rank != 0 ||
      (image.size() == reference.size() &&
       (image.empty() ||
        std::memcmp(image.data(), reference.data(), image.size() * sizeof(float)) == 0));
    if (!agree(!matches))
    {
      reportMessage(ANARI_SEVERITY_ERROR, "MPI volume gather reference comparison failed");
      return false;
    }
  }

  const auto resolveBegin = AMRProfile::Clock::now();
  try
  {
    if (rank == 0)
    {
      auto colors = this->Canvas.GetColorBuffer().WritePortal();
      auto depths = this->Canvas.GetDistancesToCamera().WritePortal();
      for (int pixel = 0; pixel < imagePixels; ++pixel)
      {
        const auto* resolved =
          image.data() + static_cast<std::size_t>(pixel) * VolumeTileComponents;
        const viskores::Vec4f_32 color(resolved[0], resolved[1], resolved[2], resolved[3]);
        colors.Set(pixel, color + colors.Get(pixel) * (1.f - color[3]));
        depths.Set(pixel, std::min(depths.Get(pixel), resolved[4]));
      }
    }
  }
  catch (...)
  {
    failed = true;
  }
  const double compositeSeconds = sortAndBlendSeconds + AMRProfile::Seconds(resolveBegin);
  const bool ok = agree(failed);
  if (ok && this->m_amrCache->Ready)
    LogVolumePhases(traceSeconds, exchangeSeconds, compositeSeconds, workingBytes);
  return ok;
}

#endif

Frame::Frame(ViskoresDeviceGlobalState* s, std::uint64_t distributedId)
  : helium::BaseFrame(s)
  , m_distributedId(distributedId)
  , m_amrCache(new AMRCoverageCache)
{
}

Frame::~Frame()
{
  wait();
#ifdef VISKORES_ENABLE_MPI
  if (this->m_communicator != MPI_COMM_NULL && ViskoresDeviceGlobalState::mpiCallsAllowed())
    MPI_Comm_free(&this->m_communicator);
#endif
  deviceState()->objectCounts.frames--;
}

bool Frame::isValid() const
{
  return m_valid;
}

ViskoresDeviceGlobalState* Frame::deviceState() const
{
  return (ViskoresDeviceGlobalState*)helium::BaseObject::m_state;
}

void Frame::commitParameters()
{
  const bool standardMode = this->deviceState()->mpiDevice;
  this->m_mpiOptOut = standardMode && !getParam<bool>("viskores.mpi", true);
  if (this->m_mpiOptOut)
    reportMessage(ANARI_SEVERITY_ERROR, "MPI device frames cannot disable MPI rendering");
  this->m_mpiEnabled = standardMode || getParam<bool>("viskores.mpi", false);
#ifdef VISKORES_ENABLE_MPI
  if (this->m_mpiEnabled)
  {
    auto pointer = getParam<void*>("mpiCommunicator", nullptr);
    this->m_requestedCommunicator = pointer ? *static_cast<MPI_Comm*>(pointer) : MPI_COMM_WORLD;
    if (standardMode)
    {
      const auto revision = pointer ? this->m_parameterCommunicatorRevision : 0;
      this->m_communicatorDirty =
        this->m_communicatorDirty || revision != this->m_committedCommunicatorRevision;
      this->m_committedCommunicatorRevision = revision;
    }
  }
#endif
  m_renderer = getParamObject<Renderer>("renderer");
  if (!m_renderer)
  {
    reportMessage(ANARI_SEVERITY_WARNING, "missing required parameter 'renderer' on frame");
  }

  m_camera = getParamObject<Camera>("camera");
  if (!m_camera)
  {
    reportMessage(ANARI_SEVERITY_WARNING, "missing required parameter 'camera' on frame");
  }

  m_world = getParamObject<World>("world");
  if (!m_world)
  {
    reportMessage(ANARI_SEVERITY_WARNING, "missing required parameter 'world' on frame");
  }

  m_valid = m_renderer && m_renderer->isValid() && m_camera && m_camera->isValid() && m_world &&
    m_world->isValid();

  m_colorType = getParam<anari::DataType>("channel.color", ANARI_UNKNOWN);
  m_depthType = getParam<anari::DataType>("channel.depth", ANARI_UNKNOWN);
  m_primIdType = getParam<anari::DataType>("channel.primitiveId", ANARI_UNKNOWN);
  m_objIdType = getParam<anari::DataType>("channel.objectId", ANARI_UNKNOWN);
  m_instIdType = getParam<anari::DataType>("channel.instanceId", ANARI_UNKNOWN);

  m_frameData.size = getParam<anari::math::uint2>("size", anari::math::uint2(10));
}

void Frame::finalize()
{
  this->Canvas =
    viskores::rendering::CanvasRayTracer(this->m_frameData.size[0], this->m_frameData.size[1]);
  this->Canvas.SetBackgroundColor(this->m_renderer->background());

  const auto numPixels = m_frameData.size[0] * m_frameData.size[1];

  m_perPixelBytes = 4 * (m_colorType == ANARI_FLOAT32_VEC4 ? 4 : 1);
  m_pixelBuffer.resize(numPixels * m_perPixelBytes);

  m_depthBuffer.resize(m_depthType == ANARI_FLOAT32 ? numPixels : 0);
  m_frameChanged = true;

  m_primIdBuffer.clear();
  m_objIdBuffer.clear();
  m_instIdBuffer.clear();

  if (m_primIdType == ANARI_UINT32)
    m_primIdBuffer.resize(numPixels);
  if (m_objIdType == ANARI_UINT32)
    m_objIdBuffer.resize(numPixels);
  if (m_instIdType == ANARI_UINT32)
    m_instIdBuffer.resize(numPixels);
}

bool Frame::getProperty(const std::string_view& name,
                        ANARIDataType type,
                        void* ptr,
                        uint64_t viskoresNotUsed(size),
                        uint32_t viskoresNotUsed(flags))
{
  if (type == ANARI_BOOL && name == "viskores.mpi.error")
  {
    helium::writeToVoidP(ptr, this->m_mpiError);
    return true;
  }
  if (type == ANARI_FLOAT32 && name == "duration")
  {
    helium::writeToVoidP(ptr, m_duration);
    return true;
  }

  return 0;
}

void Frame::renderFrame()
{
  this->refInc(helium::RefType::INTERNAL);

  auto* state = deviceState();
  state->waitOnCurrentFrame();
  state->commitBuffer.flush();
  state->currentFrame = this;

  auto render = [&, state]()
  {
    auto start = std::chrono::steady_clock::now();
    state->renderingSemaphore.frameStart();
    state->commitBuffer.flush();
    bool localError = false;
    std::vector<InstancedVolume> validVolumes;
    try
    {

      if (!this->m_valid)
      {
        localError = true;
        reportMessage(ANARI_SEVERITY_ERROR, "skipping render of incomplete frame object");
        std::fill(m_pixelBuffer.begin(), m_pixelBuffer.end(), 0);
      }
      else
      {
        reportMessage(ANARI_SEVERITY_DEBUG, "rendering frame");

        const auto& instances = this->m_world->instances();
        auto camera = this->m_camera->camera(this->m_world->bounds());

#if 0
      std::cout << "\n\nANARI camera:" << std::endl;
      camera.Print();
#endif

        std::vector<std::pair<Surface*, const Instance*>> surfacesToRender;
        std::vector<InstancedVolume> volumesToRender;

        for (const auto& instance : instances)
        {
          if (!instance->isValid())
          {
            reportMessage(ANARI_SEVERITY_DEBUG, "skip rendering invalid group");
            continue;
          }

          auto& surfaces = instance->group()->surfaces();
          for (auto* surface : surfaces)
            surfacesToRender.emplace_back(surface, instance);

          auto& volumes = instance->group()->volumes();
          for (auto* volume : volumes)
            volumesToRender.emplace_back(volume, instance);
        }

        this->Canvas.Clear();

        for (const auto& item : surfacesToRender)
        {
          const auto* surface = item.first;
          if (!surface || !surface->isValid())
          {
            reportMessage(ANARI_SEVERITY_DEBUG, "skip rendering invalid surface");
            continue;
          }
          surface->render(this->Canvas, camera, item.second);
        }

        validVolumes.clear();
        for (const auto& item : volumesToRender)
        {
          const auto* volume = item.first;
          if (volume && !volume->amrValid())
            throw std::runtime_error("AMR group and level must both be UInt32");
          if (!volume || !volume->isValid())
          {
            reportMessage(ANARI_SEVERITY_DEBUG, "skip rendering invalid volume");
            continue;
          }
          // All-ghost volumes impose neither bounds nor sampling constraints,
          // including on ranks whose entire local mesh is ghost-only.
          if (!volume->bounds().IsNonEmpty())
            continue;
          validVolumes.push_back(item);
        }
        if (!this->m_mpiEnabled)
          RenderVolumes(validVolumes, this->Canvas, camera, *this->m_amrCache);
      }
    }
    catch (const std::exception& e)
    {
      localError = true;
      reportMessage(ANARI_SEVERITY_ERROR, "Local frame rendering failed: %s", e.what());
    }
    catch (...)
    {
      localError = true;
      reportMessage(ANARI_SEVERITY_ERROR, "Local frame rendering failed");
    }
    this->m_mpiError = localError;
    if (this->m_mpiEnabled)
    {
#ifdef VISKORES_ENABLE_MPI
      if (!this->compositeOpaqueMPI(localError) || !this->compositeVolumesMPI(validVolumes))
        this->Canvas.Clear();
#else
      this->m_mpiError = true;
      this->Canvas.Clear();
      reportMessage(ANARI_SEVERITY_ERROR,
                    "Native MPI rendering requires an MPI-enabled Viskores build");
#endif
    }
    else if (localError)
      this->Canvas.Clear();
    if (!this->m_mpiEnabled || this->m_mpiRank == 0)
      this->Canvas.BlendBackground();

    state->renderingSemaphore.frameEnd();
    auto end = std::chrono::steady_clock::now();
    m_duration = std::chrono::duration<float>(end - start).count();
  };
  if (this->m_mpiEnabled)
  {
    // MPI stays on the API calling thread, including communicator setup. A
    // completed future preserves the existing frame wait/refcount lifecycle.
    std::promise<void> done;
    this->m_future = done.get_future();
    render();
    done.set_value();
  }
  else
    this->m_future = async<void>(std::move(render));
}

void* Frame::map(std::string_view channel,
                 uint32_t* width,
                 uint32_t* height,
                 ANARIDataType* pixelType)
{
  wait();

  *width = m_frameData.size[0];
  *height = m_frameData.size[1];
  if (this->m_mpiEnabled && this->m_mpiRank != 0)
  {
    *width = *height = 0;
    *pixelType = ANARI_UNKNOWN;
    return nullptr;
  }

  if (channel == "channel.color")
  {
    *pixelType = this->m_colorType;
    if (this->m_colorType == ANARI_FLOAT32_VEC4)
    {
      // change this to GetReadPointer().
      viskores::cont::ArrayHandleBasic<viskores::Vec4f_32> basicArray =
        this->Canvas.GetColorBuffer();
      return basicArray.GetWritePointer();
    }
    else if (this->m_colorType == ANARI_UFIXED8_VEC4)
    {
      this->m_intFrameBuffer.Allocate(*width * *height);
      ConvertToRGBA worklet;
      viskores::cont::Invoker invoker;
      invoker(worklet, this->Canvas.GetColorBuffer(), this->m_intFrameBuffer);
      viskores::cont::ArrayHandleBasic<viskores::UInt32> basicArray = this->m_intFrameBuffer;
      return basicArray.GetWritePointer();
    }
    else if (this->m_colorType == ANARI_UFIXED8_RGBA_SRGB)
    {
      this->m_intFrameBuffer.Allocate(*width * *height);
      ConvertToSRGBA worklet;
      viskores::cont::Invoker invoker;
      invoker(worklet, this->Canvas.GetColorBuffer(), this->m_intFrameBuffer);

      viskores::cont::ArrayHandleBasic<viskores::UInt32> basicArray = this->m_intFrameBuffer;
      // Note: Although we are returning a non-const pointer, this is
      // essentially a mistake in the ANARI API. Client code is not supposed
      // to modify the buffer.
      return const_cast<viskores::UInt32*>(basicArray.GetReadPointer());
    }
  }
  else if (channel == "channel.depth")
  {
    *pixelType = ANARI_FLOAT32;
    viskores::cont::ArrayHandleBasic<viskores::Float32> basicArray =
      this->Canvas.GetDistancesToCamera();
    // Note: Although we are returning a non-const pointer, this is
    // essentially a mistake in the ANARI API. Client code is not supposed
    // to modify the buffer.
    return const_cast<viskores::Float32*>(basicArray.GetReadPointer());
  }
  else if (channel == "channel.primitiveId" && !m_primIdBuffer.empty())
  {
    *pixelType = ANARI_UINT32;
    return m_primIdBuffer.data();
  }
  else if (channel == "channel.objectId" && !m_objIdBuffer.empty())
  {
    *pixelType = ANARI_UINT32;
    return m_objIdBuffer.data();
  }
  else if (channel == "channel.instanceId" && !m_instIdBuffer.empty())
  {
    *pixelType = ANARI_UINT32;
    return m_instIdBuffer.data();
  }

  *width = 0;
  *height = 0;
  *pixelType = ANARI_UNKNOWN;
  return nullptr;
}

void Frame::unmap(std::string_view /*channel*/)
{
  // no-op
}

int Frame::frameReady(ANARIWaitMask m)
{
  if (m == ANARI_NO_WAIT)
    return ready();
  else
  {
    wait();
    return 1;
  }
}

void Frame::discard()
{
  this->m_intFrameBuffer.ReleaseResources();
}

bool Frame::ready() const
{
  return is_ready(m_future);
}

void Frame::wait()
{
  if (m_future.valid())
  {
    m_future.get();
    if (this->deviceState()->currentFrame == this)
      this->deviceState()->currentFrame = nullptr;
    // Dropping the last internal reference may destroy this frame.
    this->refDec(helium::RefType::INTERNAL);
  }
}

void Frame::writeSample(int x, int y, const PixelSample& s)
{
  const auto idx = y * m_frameData.size[0] + x;
  auto* color = m_pixelBuffer.data() + (idx * m_perPixelBytes);
  switch (m_colorType)
  {
    case ANARI_UFIXED8_VEC4:
    {
      auto c = cvt_uint32(s.color);
      std::memcpy(color, &c, sizeof(c));
      break;
    }
    case ANARI_UFIXED8_RGBA_SRGB:
    {
      auto c = cvt_uint32_srgb(s.color);
      std::memcpy(color, &c, sizeof(c));
      break;
    }
    case ANARI_FLOAT32_VEC4:
    {
      std::memcpy(color, &s.color, sizeof(s.color));
      break;
    }
    default:
      break;
  }
  if (!m_depthBuffer.empty())
    m_depthBuffer[idx] = s.depth;
  if (!m_primIdBuffer.empty())
    m_primIdBuffer[idx] = s.primId;
  if (!m_objIdBuffer.empty())
    m_objIdBuffer[idx] = s.objId;
  if (!m_instIdBuffer.empty())
    m_instIdBuffer[idx] = s.instId;
}

} // namespace viskores_device

VISKORES_ANARI_TYPEFOR_DEFINITION(viskores_device::Frame*);
