"""Exact, label-free storage statistics for exported 16-lane endpoint slack vectors."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import resource
import struct
import time

ROOT = Path(__file__).resolve().parents[1]
ROWS_PER_SHAPE = 208 * 288
VECTOR_BYTES = 16 * 2


def inside(path):
    path = Path(path).resolve()
    if not path.is_relative_to(ROOT):
        raise ValueError("Path outside this workspace")
    return path


def analyze(path, shapes):
    data = path.read_bytes()
    expected = shapes * ROWS_PER_SHAPE * VECTOR_BYTES
    if len(data) != expected:
        raise ValueError(f"Unexpected envelope size: {path}: {len(data)} != {expected}")
    frequencies = Counter(data[i:i + VECTOR_BYTES] for i in range(0, len(data), VECTOR_BYTES))
    per_shape = []
    for shape in range(shapes):
        begin = shape * ROWS_PER_SHAPE * VECTOR_BYTES
        end = begin + ROWS_PER_SHAPE * VECTOR_BYTES
        per_shape.append(len({data[i:i + VECTOR_BYTES] for i in range(begin, end, VECTOR_BYTES)}))
    finite_hist, infinity_entries, nonzero_min_rows, maximum_finite = Counter(), 0, 0, 0
    for raw, count in frequencies.items():
        values = struct.unpack("<16H", raw)
        finite = [v for v in values if v != 65535]
        finite_hist[len(finite)] += count
        infinity_entries += (16 - len(finite)) * count
        if not finite or min(finite) != 0:
            nonzero_min_rows += count
        if finite:
            maximum_finite = max(maximum_finite, max(finite))
    rows = shapes * ROWS_PER_SHAPE
    id_width = 2 if len(frequencies) <= 65536 else 4
    result = dict(path=str(path), sha256=hashlib.sha256(data).hexdigest(), rows=rows,
                  dense_bytes=len(data), global_unique_vectors=len(frequencies),
                  unique_vectors_per_shape=per_shape, per_shape_dictionary_vectors=sum(per_shape),
                  global_index_width_bytes=id_width, global_index_bytes=rows * id_width,
                  global_dictionary_bytes=len(frequencies) * VECTOR_BYTES,
                  global_total_bytes=rows * id_width + len(frequencies) * VECTOR_BYTES,
                  per_shape_u16_total_bytes=rows * 2 + sum(per_shape) * VECTOR_BYTES,
                  finite_lane_count_histogram=dict(sorted(finite_hist.items())),
                  infinity_entries=infinity_entries, maximum_finite_slack=maximum_finite,
                  nonzero_or_empty_min_rows=nonzero_min_rows,
                  most_frequent_vector_counts=sorted(frequencies.values(), reverse=True)[:16])
    return result, set(frequencies)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--target", type=Path, required=True)
    parser.add_argument("--shapes", type=int, default=8)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = inside(args.output)
    if output.exists():
        parser.error("Refusing to overwrite statistics")
    if args.shapes <= 0:
        parser.error("Positive shape count required")
    tick = time.process_time()
    source, source_set = analyze(inside(args.source), args.shapes)
    target, target_set = analyze(inside(args.target), args.shapes)
    shared = source_set | target_set
    shared_width = 2 if len(shared) <= 65536 else 4
    rows = source["rows"] + target["rows"]
    result = dict(schema=1, labels_used=False, path_search=False,
                  scope="Exact exported-vector identity statistics; no fitting or model evaluation",
                  source=source, target=target,
                  shared_dictionary=dict(unique_vectors=len(shared),
                                         overlap_vectors=len(source_set & target_set),
                                         index_width_bytes=shared_width,
                                         index_bytes=rows * shared_width,
                                         dictionary_bytes=len(shared) * VECTOR_BYTES,
                                         total_bytes=rows * shared_width + len(shared) * VECTOR_BYTES),
                  cpu_s=time.process_time() - tick,
                  peak_rss_bytes=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss * 1024,
                  tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("x") as stream:
        json.dump(result, stream, indent=2)
        stream.write("\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
