# All-Intra hardware integration plan

Reference is ngvanhoi/edabk-hevc gen2.2-tq-opt 7400f1b, fast Main 8-bit 4:2:0.
Hardware branch nguyen-ba-duc starts at c69be26. Keep the model unchanged.
Use the 64x64 CTU stride and valid dimensions at right and bottom edges.

| Step | Implementation boundary | Acceptance |
|---|---|---|
| 1 | IntraPreAnalysis, gradients, SATD, edge pruning and 4x4 TS flags | Match all 341 slots, including clipped CTUs |
| 2 | IntraRdoSearch, MPM, late SATD, stable top K, StaticRateEstimator and winner TQ | Match trial costs, winning luma/chroma and coefficients |
| 3 | FlatEncCu split traversal and deterministic RQT | Match ordered leaves, boundary splits and rollback of losing trials |
| 4 | Inverse TQ, reconstruction, reference availability and tile line buffers | Compare pre-filter Y/Cb/Cr after every winning TU |
| 5 | DeblockingFilter and DeblockingPicture edge scheduler | Match vertical then horizontal edge windows including CTU boundaries |
| 6 | EncSampleAdaptiveOffset statistics, mode/merge decision and SampleAdaptiveOffset application | Compare syntax and filtered CTUs for all boundary masks |
| 7 | PS/PL, DDR stride and burst transfers, bounded bitstream destination | Test padded strides, stalls, cache coherence and overflow |
| 8 | CtuStreamPipeline with RTL TQ, CABAC and NAL packing | Decode 128x128, 416x240 and 1080p with HM, compare reconstruction, route ZCU104 |
| 9 | Tile replication and board validation | Test 66x66 through 4K, record cycles, throughput and power |

Do not feed raw trial coefficients to CABAC. Commit winning syntax only.
References for prediction must precede DBF and SAO. Store pre-SAO halos
separately from destinations. Revalidate existing RTL against the new
quantization and syntax paths before full integration.

## Current milestone

Steps 1 through 7 have synthesized building blocks. Step 8 runs host
integration and file-based RTL replay. Step 9 has CPU Tile regressions
only. See [measured results and remaining tasks](../../docs/reports/gen22-fpga.md).
The next FPGA milestone is a live single-tile control path with bounded
trial buffers, PS command queues and rate-table loading. Use the joint
64x64 case as the first regression, then expand to the step 8 matrix.
