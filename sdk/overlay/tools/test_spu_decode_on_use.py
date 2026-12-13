"""Compare both compiled SPU decoders, including instruction fetch and branch targets."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
spu = root / "runtime/spu"
cc = [os.getenv("CC", "cc"), "-std=gnu17", "-O3", "-ffp-contract=off",
      "-UNDEBUG", "-I"+str(root/"include"), "-I"+str(spu),
      str(spu/"tests/test_spu_decode_on_use.c")]
with tempfile.TemporaryDirectory(prefix="spu-decode-") as tmp:
    subprocess.run([*cc, "-c", "-o", "reference.o"], cwd=tmp, check=True)
    subprocess.run([*cc, "-DSPU_DECODE_ON_USE", "reference.o", "-lm", "-o", "compare"],
                   cwd=tmp, check=True)
    subprocess.run(["./compare"], cwd=tmp, check=True, timeout=30)
