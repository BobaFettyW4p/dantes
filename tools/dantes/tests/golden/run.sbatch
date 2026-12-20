#!/bin/bash
#SBATCH --job-name=dantes-sma-grid-20260102T030405Z
#SBATCH --array=0-14%6
#SBATCH --requeue
#SBATCH --output=/results/sma-grid-20260102T030405Z/slurm-%A_%a.out
/opt/dantes/bin/dantes-bt --manifest /results/sma-grid-20260102T030405Z/manifest.jsonl --index $SLURM_ARRAY_TASK_ID \
  --results /results/sma-grid-20260102T030405Z
