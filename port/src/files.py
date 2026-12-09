# work/forks/files.json -> work/forks/manifest.tsv (names in Mac Roman), program folder first
import json,sys
d=json.load(open('work/forks/files.json',encoding='utf-8'))
rank=lambda f:(0 if f['path'].startswith('/Source/') else 1, f['path'].count('/'), f['path'])
with open('work/forks/manifest.tsv','wb') as o:
    for f in sorted(d['files'],key=rank):
        row=[str(f['n']),f['name'],f['type'],f['creator'],str(f['data']),str(f['rsrc']),f['path'].rsplit('/',1)[0]]
        o.write('\t'.join(row).replace('\r','\\r').encode('mac_roman','replace')+b'\n')
