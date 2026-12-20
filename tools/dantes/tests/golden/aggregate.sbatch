#!/bin/bash
#SBATCH --job-name=dantes-agg-sma-grid-20260102T030405Z
#SBATCH --output=/results/sma-grid-20260102T030405Z/aggregate-%j.out
/opt/dantes/bin/dantes-aggregate --results /results/sma-grid-20260102T030405Z --expect 15
