Import("env")
import os
import sys

project = env.subst("$PROJECT_DIR")
checker = os.path.join(project, "scripts", "check_partitions.py")
env.AddPreAction(
    "buildprog",
    env.VerboseAction(f'"{sys.executable}" "{checker}"', "Checking DIV partition table"),
)
