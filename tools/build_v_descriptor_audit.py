"""Build and run the fixed, label-free V descriptor audit once; no inference."""
from __future__ import annotations
import argparse
import json
import sys
from pathlib import Path
import build_pgo as b
from build_envelope_runtime import dependencies


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out-dir", type=Path, required=True)
    parser.add_argument("--cpu", type=int, default=6)
    parser.add_argument("--execute", action="store_true")
    args = parser.parse_args()
    if sys.platform != "linux":
        parser.error("Linux/WSL only")
    output = b.inside(args.out_dir, b.ROOT / "build")
    if output.exists():
        parser.error("Fresh output directory required")
    source = b.ROOT / "tools/experiments/audit_v_descriptors.cpp"
    flags = b.BASE_FLAGS.copy()
    if not args.execute:
        print(json.dumps({"action": "plan_only", "source": str(source), "flags": flags,
                          "out_dir": str(output), "cpu": args.cpu,
                          "scope": "One original V expansion with read-only observer; no C/H/ring or requests/labels",
                          "dictionary_limit": 16384, "global_fold_radius": 49}))
        return
    compiler, compiler_identity = b.compiler_identity("g++")
    lineage = b.ROOT / "build/experiments/lazy120-frozen-winners-v1/generation.json"
    required = json.loads(lineage.read_text())["required_assets_sha256"]
    asset_directory = b.ROOT / "runtime/assets"
    assets = {path.name: b.sha(path) for path in sorted(asset_directory.iterdir()) if path.is_file()}
    if assets != required or len(assets) != 22:
        raise RuntimeError("asset identity differs from frozen W semantic lineage")
    sources = dependencies(compiler, flags, source)
    tool_identity = {str(path): b.sha(path) for path in (
        Path(__file__), b.ROOT / "tools/build_pgo.py", b.ROOT / "tools/build_envelope_runtime.py",
        b.ROOT / "tools/experiments/v_descriptor_audit_design.md")}
    output.mkdir(parents=True)
    manifest = {"status": "building", "compiler": compiler_identity, "flags": flags,
                "cpu": args.cpu, "sources": sources, "assets": assets,
                "lineage": {"path": str(lineage), "sha256": b.sha(lineage)},
                "tools": tool_identity,
                "fixed_contract": {"dictionary_limit_per_sign": 16384, "global_fold_radius": 49,
                                   "source_conditional_policy_registered": False},
                "scope": "Capacity and exact periodicity evidence only; diagnostic CPU is not production/platform performance"}

    def save() -> None:
        b.save(output / "manifest.json", manifest)

    save()
    try:
        binary, report = output / "audit-v-descriptors", output / "report.json"
        command = ["taskset", "-c", str(args.cpu), compiler, *flags, str(source), "-o", str(binary), "-llzma"]
        manifest["compile"] = b.compile_stage(command, output / "build.log")
        manifest["binary_sha256"] = b.sha(binary)
        run_command = [str(binary), "-in", str(asset_directory), "-out", str(report)]
        manifest["run"] = b.train(run_command, output / "run.log", 600, args.cpu)
        manifest["run"]["scope"] = "Single audit execution, not PGO training or estimator inference"
        save()
        if manifest["run"]["failure"]:
            raise RuntimeError(manifest["run"]["failure"])
        result = json.loads(report.read_text())
        assert result["schema"] == "v-descriptor-capacity-period-audit-v1"
        assert result["status"] == "complete_audit_not_a_production_candidate"
        assert result["dictionary_limit_per_sign"] == 16384 and result["fixed_fold_radius"] == 49
        assert len(result["signs"]) == 2
        for sign, row in enumerate(result["signs"]):
            assert row["sign"] == sign and row["words"] == 99_919_872
            assert row["capacity_exceeded"] == (row["distinct_metadata"] > 16384)
            assert row["maximum_assigned_id"] == min(row["distinct_metadata"], 16384) - 1
            assert len(row["period_by_source_direction"]) == 416
            if not row["capacity_exceeded"]:
                assert row["numeric_pattern_checks_all_ky_0_45"] == row["distinct_metadata"]
        outputs = {report.name: {"bytes": report.stat().st_size, "sha256": b.sha(report)}}
        for sign, row in enumerate(result["signs"]):
            for suffix in ("keys", "dictionary"):
                path = Path(str(report) + f".s{sign}.{suffix}.u32")
                if result["dictionary_candidate_pass"]:
                    assert path.stat().st_size == 4 * row["distinct_metadata"]
                    outputs[path.name] = {"bytes": path.stat().st_size, "sha256": b.sha(path)}
                else:
                    assert not path.exists(), "partial dictionary was exported after capacity failure"
        assert dependencies(compiler, flags, source) == sources
        assert b.sha(lineage) == manifest["lineage"]["sha256"]
        for name, digest in assets.items():
            assert b.sha(asset_directory / name) == digest, name
        assert {str(path): b.sha(Path(path)) for path in tool_identity} == tool_identity
        manifest.update(status="passed_audit", result_summary={
            "dictionary_candidate_pass": result["dictionary_candidate_pass"],
            "distinct_metadata": [row["distinct_metadata"] for row in result["signs"]],
            "global_R49_candidate_pass": result["global_R49_candidate_pass"],
            "global_R49_mismatch_words": result["global_R49_mismatch_words"],
            "source_conditional_R49_eligible_count_descriptive_only": result["source_conditional_R49_eligible_count_descriptive_only"]},
            outputs=outputs, closure="all source, tool, lineage and 22 asset identities rechecked")
        save()
        print(json.dumps(manifest["result_summary"]))
    except BaseException as error:
        manifest.update(status="failed_audit", error=str(error))
        save()
        raise


if __name__ == "__main__":
    main()
