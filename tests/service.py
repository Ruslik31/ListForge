#!/usr/bin/env python3
"""Exercise only a -DLF_TEST executable in an isolated directory."""
import sys, subprocess as sp, tempfile, json, os, threading, time
from pathlib import Path
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
binary=Path(sys.argv[1]).resolve()
assert b'./config/lists' in binary.read_bytes(), 'Test build required (-DLF_TEST)'
tmp=tempfile.TemporaryDirectory()
os.chdir(tmp.name)
body=b"origin.example\n0.0.0.0 ad.example\n192.0.2.0/24\n"
class H(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path!='/list':
            self.send_error(404);return
        self.send_response(200);self.send_header('Content-Length',str(len(body)));self.end_headers();self.wfile.write(body)
    def log_message(self,*a):pass
server=ThreadingHTTPServer(('127.0.0.1',0),H)
threading.Thread(target=server.serve_forever,daemon=True).start()
url='http://127.0.0.1:%s/list'%server.server_port
def call(m,**kwargs):
    a=sp.check_output([binary,'call',m],input=json.dumps(kwargs).encode(),timeout=12)
    return json.loads(a)
def cfg(id,**kw):
    d=dict(id=id,name=id,enabled=True,manual='',exclude='',urls='',refs=[],subtract=[],compact=True,formats=[],interval=0,min=1)
    d.update(kw);return d
def save(d):return call('save',data=json.dumps(d))
def tick():sp.run([binary,'tick'],timeout=20,check=True)
def stat(id):
    return next(x for x in call('status')['items'] if x['id']==id)
def read(id):return call('chunk',id=id,format='plain',offset=0)
# The offline example from the README must work without any external sources.
example=cfg('video',compact=False,manual='video.example.org\ncdn.example.org\nVIDEO.example.org\n192.0.2.0/24\n2001:db8::1')
assert save(example)['ok']
tick()
assert set(read('video')['data'].splitlines())=={'video.example.org','cdn.example.org','192.0.2.0/24','2001:db8::1'}
assert stat('video')['count']==4
assert call('remove',id='video')['ok']
print('OK: offline README example')
# Mixed outputs may be streamed instead of keeping a second copy in tmpfs.
names=''.join('sample%04d.example\n'%i for i in range(980))
ips='192.0.2.0/24\n2001:db8::1\n'
mixed=cfg('mixed',manual=names+ips,compact=False)
plain=Path('data/out/mixed/current/plain.txt')
assert save(mixed)['ok'];tick()
assert plain.read_text()==names+ips
assert 'error' in save({**mixed,'lazyPlain':'yes'})
assert save({**mixed,'lazyPlain':True})['ok'];tick()
assert not plain.exists() and stat('mixed')['plainVirtual']
assert stat('mixed')['bytes']==len(names+ips)
def page(offset):
    return call('chunk',id='mixed',format='plain',offset=offset)
one=page(0);two=page(one['next'])
assert not one['eof'] and two['eof'] and one['version']==two['version']
assert one['data']+two['data']==names+ips
assert page(len(names)-3)['data']==names[-3:]+ips
assert page(len(names))['data']==ips and page(len(names)+2)['data']==ips[2:]
assert page(len(names+ips))['eof'] and 'error' in page(len(names+ips)+1)
assert not plain.exists()
assert save(cfg('inc',refs=['mixed']))['ok']
assert save(cfg('sub',manual='sample0001.example\nunique.example\n192.0.2.1',subtract=['mixed']))['ok']
tick()
assert read('sub')['data']=='unique.example\n'
assert read('inc')['data']==one['data']
assert save({**mixed,'lazyPlain':True,'manual':'another.example\n'+ips})['ok'];tick()
assert read('inc')['data']=='another.example\n'+ips
assert save({**mixed,'min':5000})['ok'];tick()
assert stat('mixed')['error'] and stat('mixed')['plainVirtual']
assert page(0)['data']=='another.example\n'+ips
assert save(mixed)['ok'];tick()
assert plain.read_text()==names+ips and not stat('mixed')['plainVirtual']
assert save({**mixed,'lazyPlain':True,'manual':'solo.example'})['ok'];tick()
assert plain.is_symlink() and plain.read_text()=='solo.example\n'
for k in ('inc','sub','mixed'): assert call('remove',id=k)['ok']
print('OK: mixed virtual TXT, offsets, references, failed rebuild, file compatibility')
a=cfg('base',urls=url,interval=5)
b=cfg('omit',manual='ad.example\n192.0.2.128/25')
c=cfg('all',refs=['base'],subtract=['omit'],manual='2001:db8::1\n||custom.example^\ncdn.custom.example',formats=['ipv4','ipv6','hosts','dnsmasq','adblock','clash','singbox','geosite'])
d=cfg('next',refs=['all'])
for x in [a,b,c,d]:assert save(x)['ok']
tick()
v=read('next')
assert set(v['data'].splitlines())==set('custom.example origin.example 192.0.2.0/25 2001:db8::1'.split()),(v,call('status'))
assert len(list(Path('data/out/all/current').iterdir()))==11
assert json.loads(call('chunk',id='all',format='singbox',offset=0)['data'])['rules'][0]['ip_cidr']==['192.0.2.0/25','2001:db8::1/128']
assert 'error' in call('remove',id='base')
assert 'error' in save({**a,'refs':['next']})
assert 'error' in save({**a,'id':'../foo'})
assert 'error' in save({**a,'urls':'file:///etc/hosts'})
assert 'error' in call('settings',storage='/etc',budget=8,reserve=8)
assert 'error' in call('chunk',id='all',format='../../tmp',offset=0)
assert call('build',id='base')['ok'];tick()
assert read('next')['version']==v['version']
body+=b'new.example\n'
# Simulate time passing for the URL source without requesting dependent lists.
p=Path('run/base.status');st=json.loads(p.read_bytes());st['checked']-=301;p.write_text(json.dumps(st))
tick();v2=read('next');assert 'new.example' in v2['data'] and v2['version']!=v['version']
assert save({**b,'manual':b['manual']+'\nnew.example'})['ok'];tick()
assert read('next')['data']==v['data']
good=body
# A manual rebuild of the whole graph can coincide with a brief outage.
# An unchanged parent recovering must still unblock manual-only children.
body=b''
assert call('build',id='')['ok'];tick()
assert stat('all')['error'] and stat('next')['error']
body=good
assert call('build',id='base')['ok'];tick()
assert not stat('all')['error'] and not stat('next')['error'],call('status')
assert read('next')['data']==v['data']
# A failed format change must still expose only the files that were published.
assert save({**c,'formats':[],'min':1000})['ok'];tick()
assert stat('all')['error'] and set(stat('all')['formats'])==set(c['formats'])
assert save(c)['ok'];tick()
assert not stat('all')['error']
for bad in [b'<html>Server error</html>',b'not valid\n',b'',b'ab'*8192]:
    before=read('base');body=bad;call('build',id='base');tick()
    assert stat('base')['error'] and read('base')==before
assert call('settings',storage='./data',budget=1,reserve=8)['ok']
body=''.join('item-%06d.example.org\n'%i for i in range(120000)).encode()
tick();assert stat('base')['error'] and read('base')==before
assert call('settings',storage='./data',budget=64,reserve=8)['ok']
tick();assert stat('base')['count']==120000 and not stat('base')['error'],stat('base')
assert stat('next')['count']==120002,stat('next')
assert not Path('data/work').exists()
assert len(list(Path('data/out/next').glob('gen-*')))==1
for x in [d,c,b,a]:assert call('remove',id=x['id'])['ok']
assert call('status')['items']==[]
server.shutdown()
print('OK: 11 formats / 3-stage timed cascade / subtract / quota / invalid updates / 120k records / delete')
# A full chain reaches the high bit of the graph and changes in one pass.
first=cfg('s00',manual='first.example')
assert save(first)['ok']
for i in range(1,64):
    assert save(cfg('s%02d'%i,refs=['s%02d'%(i-1)]))['ok']
assert 'error' in save(cfg('overflow',manual='extra.example'))
assert 'error' in save({**first,'refs':['s63']})
tick()
assert read('s63')['data']=='first.example\n'
assert save({**first,'manual':'replacement.example'})['ok']
tick()
assert read('s63')['data']=='replacement.example\n'
print('OK: 64 lists, last dependent updated; 65th list and cycle rejected')
for name,text in [('integration','echo "$1" >> calls\ntest ! -e reject'),('detour-update','exit 0')]:
    Path(name).write_text('#!/bin/sh\n'+text+'\n')
    Path(name).chmod(0o700)
assert call('status')['detourInstalled'] and not call('status')['detour']
assert save({**first,'manual':'another.example'})['ok']
tick()
assert not Path('calls').exists()
pref=dict(storage='./data',budget=64,reserve=8)
assert call('settings',**pref,detour=True)['ok']
assert call('status')['syncPending']
tick(); tick()
assert Path('calls').read_text()=='sync\n'
assert call('settings',**pref)['ok'] and call('status')['detour']
Path('reject').touch()
assert save({**first,'manual':'batch.example'})['ok']
tick(); tick()
assert Path('calls').read_text()=='sync\nsync\n' and call('status')['syncFailed']
assert read('s63')['data']=='batch.example\n'
Path('reject').unlink()
os.utime('run/detour.failed',(time.time()-305,)*2)
tick()
assert not call('status')['syncFailed'] and not call('status')['syncPending']
assert call('settings',**pref,detour=False)['ok']
assert call('build',id='s00')['ok']
tick()
assert Path('calls').read_text()=='sync\nsync\nsync\n'
print('OK: optional Detour bridge, one call per batch, retry and switch off')
for i in reversed(range(64)):assert call('remove',id='s%02d'%i)['ok']
# Mirrors detour's UCI order. Only domains may be shadowed across policies.
routes=Path('config/routes.json')
def plan(*names):
    routes.write_text(json.dumps({'policies':[dict(lists=[n],domains=['keep.example'] if n=='manual' else []) for n in names]}))
plan('manual','aa','bb','cc')
aa=cfg('aa',priority='profile',manual='foo.example\nkeep.example\n192.0.2.0/24')
bb=cfg('bb',priority='profile',manual='foo.example\na.foo.example\nbbb.example\n192.0.2.1')
cc=cfg('cc',priority='fallback',manual='c.example\nbbb.example\nfoo.example\nb.foo.example\nkeep.example\nx.keep.example')
assert 'error' in save({**aa,'priority':'bad'})
for x in [cc,bb,aa]:assert save(x)['ok']
tick()
assert read('aa')['data']=='foo.example\n192.0.2.0/24\n'
assert set(read('bb')['data'].splitlines())=={'a.foo.example','bbb.example','192.0.2.1'}
assert read('cc')['data']=='c.example\n',stat('cc')
assert save({**aa,'manual':'new.example'})['ok']
tick()
assert 'foo.example' in read('bb')['data'].splitlines()
assert save(aa)['ok']
tick()
plan('manual','bb','aa','cc')
tick()
assert read('aa')['data']=='192.0.2.0/24\n'
assert 'foo.example' in read('bb')['data'].splitlines()
assert save({**bb,'min':1000})['ok']
tick()
assert stat('bb')['error'] and not stat('aa')['error']
assert save({**aa,'exclude':'=foo.example','manual':'foo.example\nchild.foo.example'})['ok']
tick()
assert read('aa')['data']=='child.foo.example\n'
routes.unlink()
tick()
assert stat('aa')['error'] and read('aa')['data']=='child.foo.example\n'
plan('manual','aa','bb','cc')
assert save(bb)['ok']
tick()
assert not stat('aa')['error'] and not stat('bb')['error']
print('OK: policy priority / exact names / manual rules / reorder / last good result / recovery')
for value in ['https://a.example', 'a;b.example', 'a..example', 'a.example\nbad value', '127.0.0.1', 'user@a.example', 'x.'+'a'*64, 'x.example\n'*65]:
    assert 'error' in save({**aa,'protect':value}),value
assert save({**aa,'protect':'a.example\nb.example'})['ok']
assert stat('aa')['guard']=='waiting' and 'error' in call('remove',id='aa')
Path('run/guard.state').write_text('{"aa":"vpn"}')
assert stat('aa')['guard']=='vpn'
assert save(aa)['ok'] and call('remove',id='aa')['ok']
print('OK: protected names / invalid entries / status / explicit disable')
