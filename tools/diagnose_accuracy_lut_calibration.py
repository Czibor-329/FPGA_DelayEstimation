"""Fit one development-only candidate in the existing lossless-LUT key space.

The key expression and inference cost are fixed. Only table values are fitted;
the production lossless table is never overwritten.
"""
import argparse
import csv
import re
from pathlib import Path
import numpy as np
from diagnose_accuracy import ROOT,load_matrix,save,sha
from diagnose_accuracy_calibration import pair_split,fit_table,loss
from diagnose_accuracy_forest_lut import keys


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--golden',type=Path,required=True)
    p.add_argument('--details',type=Path,required=True)
    p.add_argument('--output-dir',type=Path,required=True)
    a=p.parse_args();a.output_dir.mkdir(parents=True,exist_ok=False)
    x=load_matrix(a.details)
    with a.golden.open(newline='') as f:
        r=csv.reader(f);next(r);y=np.fromiter((int(v[-1]) for v in r),dtype=np.int32)
    assert len(y)==len(x)
    header_path=ROOT/'src/components/forest/forest_lut_table.hpp'
    header=header_path.read_text()
    body=re.search(r'TABLE\[TABLE_SIZE\+3\]\s*=\s*\{(.*?)\};',header,re.S).group(1).strip().rstrip(',')
    table=np.fromstring(body,sep=',',dtype=np.int16)[:-3]
    assert len(table)==72576
    key=keys(x);base=x[:,64].astype(np.int32);train=pair_split(x);hold=~train
    assert np.array_equal(np.maximum(0,x[:,0]+table[key]),base)
    def metrics(pred):
        error=loss(y,pred)
        return dict(train_accuracy=100*(1-float(error[train].mean())),
                    development_holdout_accuracy=100*(1-float(error[hold].mean())),
                    all_accuracy=100*(1-float(error.mean())),
                    changes=int((pred!=base).sum()))
    protocol=dict(golden_sha256=sha(a.golden),details_sha256=sha(a.details),table_sha256=sha(header_path),
                  split='same directed-coordinate-pair SplitMix64 split as calibration01; modulo10<7 trains',
                  training_rows=int(train.sum()),holdout_rows=int(hold.sum()),
                  minimum_train_support=128,delta_min=-32,delta_max=64,
                  objective='official tanh loss after integer delta and max(0), no additional weights',
                  candidates=1,scope='Only development01 labels; no independent confirmation data read.')
    save(a.output_dir/'protocol.json',protocol)
    offsets,counts=fit_table(y,base,key,train,128,-32,64)
    offsets=np.pad(offsets,(0,len(table)-len(offsets)))
    fitted=table+offsets
    assert fitted.min()>=-128 and fitted.max()<=127
    pred=np.maximum(0,x[:,0].astype(np.int32)+fitted[key])
    np.save(a.output_dir/'table.npy',fitted.astype(np.int8))
    np.save(a.output_dir/'pred.npy',pred)
    report=dict(protocol=protocol,baseline=metrics(base),candidate=metrics(pred),
                table_entries=len(table),changed_entries=int((offsets!=0).sum()),
                train_occupied_entries=int((counts>0).sum()),
                train_eligible_entries=int((counts>=128).sum()),
                unsupported_holdout_rows=int((counts[key[hold]]<128).sum()),
                value_min=int(fitted.min()),value_max=int(fitted.max()),
                max_abs_delta=int(np.abs(offsets).max()))
    save(a.output_dir/'results.json',report)
    print(report,flush=True)


if __name__=='__main__':main()
