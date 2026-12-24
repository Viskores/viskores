# Collective ANARI MPI properties and final device release

The explicit MPI ANARI device now synchronizes frame/world WAIT property queries,
including unsupported names, wrong types, and queries before rendering. World
bounds are reduced over the device bootstrap communicator, including empty ranks.
NO_WAIT introduces no new MPI collectives; global world bounds are unavailable
without WAIT.

Final application device release drains pending local work and internal child
references, then synchronizes before deleting the device. Nonfinal device releases
remain local. Frame wait clears the device's current-frame pointer before dropping
a potentially final internal reference.

Permanent regressions cover 1/2/3 ranks, communicator scopes, query/rejection
recovery, child cleanup, retained device references, and MPI thread levels.
`ANARI_KHR_DATA_PARALLEL_MPI` remains unadvertised pending full mode qualification.

Structured-volume sampling now retains FloatDefault coordinate precision through
endpoint clamping and cell lookup. This fixes compilation with
Viskores_USE_DOUBLE_PRECISION=ON and prevents clamped coordinates from rounding
back outside the volume before lookup. Ray distances and colors remain Float32.
