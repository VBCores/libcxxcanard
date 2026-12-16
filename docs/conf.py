from pathlib import Path
import subprocess

project = "libcxxcanard"
author = "Igor Beschastnov"
extensions = ["breathe", "sphinx_rtd_theme"]
html_theme = "sphinx_rtd_theme"
exclude_patterns = ["_build", "doxygen"]
highlight_language = "cpp"

docs_dir = Path(__file__).resolve().parent
subprocess.run(["doxygen", "Doxyfile"], cwd=docs_dir, check=True)
breathe_projects = {project: str(docs_dir / "doxygen/xml")}
breathe_default_project = project

# These identifiers in public signatures belong to dependencies or non-public bases.
nitpick_ignore_regex = [
    ("cpp:identifier", r"u?int(8|16|32|64)_t|size_t|millis_t|co_await"),
    ("cpp:identifier", r"Canard[A-Za-z]+|FDCAN_HandleTypeDef|uavcan_.*"),
    ("cpp:identifier", r"AbstractAllocator|AbstractCANProvider|IHasFilter|TransferListener"),
]
