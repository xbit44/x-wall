"""Run with Python 3.8+, a door executable, and a directory containing its stock art."""
import concurrent.futures, datetime, os, re, shutil, socket, struct, subprocess, sys, tempfile
from pathlib import Path
exe=str(Path(sys.argv[1]).resolve())
art=Path(sys.argv[2]).resolve()
def door32(level=20,account=2,name="joe",sock=None,ansi=1):
    return ['0' if sock is None else '2',sock or 0,38400,'SFX',account,'Joseph',name,level,10,ansi,1]
def drp():
    return ['1.0','stdio','','joe','unique',80,25,'Y','N','','2099-12-31T23:59:59Z','CP437','en','SFX','Test board','sysop',20,1,'Y']
def ini(time=300):
    stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
    return ['[file]','FILE_UTF8=1','FILE_TIME='+stamp,'[user]','USER_ALIAS=Joe','USER_NUMBER=2','USER_ROLE=user',
            '[terminal]','TERM_TYPE=ansi','TERM_COLS=80','TERM_ROWS=25','[comm]','COMM_TYPE=stdio','COMM_CHARSET=UTF-8',
            '[session]','TIME_LEFT='+str(time),'[x-sfx]','X_SFX_LEVEL=20']
def drop(rows,fn='DOOR32.SYS'):
    p=root/fn
    p.write_bytes(('\r\n'.join(map(str,rows))+'\r\n').encode())
    return str(p)
def launch(keys=b'N',path=None,opts=('--no-fade',),code=0):
    args=[exe,'--dir',str(root)]+list(opts)
    if path:args+=['--drop',path]
    r=subprocess.run(args,cwd=root,input=keys,capture_output=True,timeout=14)
    assert r.returncode==code,(r.returncode,r.stderr,r.stdout[-100:])
    return r.stdout
def test_socket():
    with socket.socket() as listen, socket.socket() as client:
        listen.bind(('127.0.0.1',0));listen.listen(1)
        client.connect(listen.getsockname())
        client.settimeout(10)
        child,_=listen.accept()
        with child:
            child.set_inheritable(True)
            fd=child.fileno()
            opts={'close_fds':False} if os.name=='nt' else {'pass_fds':(fd,)}
            with subprocess.Popen([exe,'--drop',drop(door32(sock=fd)),'--dir',str(root),'--no-fade'],
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,**opts) as p:
                client.sendall(b'Ysocket test\rYx')
                output=b''
                child.close()
                while True:
                    part=client.recv(8192)
                    if not part: break
                    output+=part
                assert p.wait(6)==0,p.stderr.read()
                assert b'Added!' in output and output.endswith(b'\x1b[H')
def tests():
    p=drop(door32())
    ansi_frame=root/'x-wall.ans'
    shutil.copyfile(art/'x-wall.ans',ansi_frame)
    rows=ansi_frame.read_bytes().splitlines()
    assert len(rows)==22
    visible=[re.sub(rb'\x1b\[[0-9;]*m',b'',line) for line in rows]
    assert max(map(len,visible))==79
    assert all(len(line)==79 and line[1:78]==b' '*77 for line in visible[7:21])
    out=launch(b'\r')
    assert b'SAUCE' not in out and b'The wall is empty!' in out and b'\x1b[23;25H' in out
    assert rows[0] in out and b'Add something?' in out and not data.exists()
    version=subprocess.check_output([exe,'--version'])
    assert b'X-Wall' in version and b'CodeFenix' in version and b'LolWall' in version
    assert b'x-wall --drop' in subprocess.check_output([exe,'--help'])
    # Compare terminal bytes including styles, fixed column widths and redraws.
    reset=b'\x1b[0m'
    def button(word,selected):
        if selected:return b'\x1b[44m\x1b[1;37m['+word+b']'+reset
        return b'\x1b[1;34m '+word+b' '
    def bar(first,second):
        a=button(first,True)+button(second,False)+reset
        b=button(first,False)+button(second,True)+reset
        return a,b'\x1b[9D'+b+b'\x1b[9D'+a
    mark=b'\x1b[1;34m[\x1b[1;36m\xfb\x1b[1;34m] \x1b[1;33m'
    no,toggle=bar(b'No',b'Yes')
    yes,confirm=bar(b'Yes',b'No')
    out=launch(b'\x1b[C\x1b[D \t\r',p)
    assert mark+b'Add something? '+no+toggle*2 in out and out.count(b'Add something?')==1
    assert mark.replace(b'\xfb','\u221a'.encode()) in launch(b'N',drop(ini(),'DOORDROP.INI'))
    out=launch(b'\x1b[C\rTesting\r\x1b[D\rX',p)
    assert mark+b'OK? '+yes+confirm.split(b'\x1b[9D'+yes)[0] in out and not data.exists()
    print('PASS fixed buttons, blue lightbar, CP437/UTF-8 checkmark, arrows, Space, Tab and cancel')
    sample=b'This is how it looks when a |09caller |07adds text!|06!|04!|02!'
    out=launch(b'Y'+sample+b'\r\x1b[D\x1b[C\rX',p)
    assert mark+b'OK? '+yes+confirm in out
    assert b'48 of 60' in out and b'\x1b[1;34mcaller' in out and b'Pipe colors:' in out
    assert data.read_bytes()==b'|03            JOE|08: |07'+sample+b'|07|16\n'
    assert b'Added!' in out and out.endswith(b'\x1b[?25h\x1b[2J\x1b[H')
    assert b'\x1b[8;2H' in out and b'\x1b[8;1H' in out
    assert launch(b'N',p,()).count(b'\x1b[8;2H')==4
    before=data.read_bytes()
    for seq in [b'Ytext\rNx',b'Y\x1b',b'Y   \rX',b'Y|03\rX',b'Yon hangup',b'Ytest\r',b'\x1b',b'N']:
        launch(seq,p)
        assert data.read_bytes()==before
    out=launch(b'\x1b[C\r'+b'Z'*61+b'\r\x08\rYx',p)
    assert b'61 of 60' in out and b'Z'*60+b'|07|16' in data.read_bytes()
    assert launch(b'Yabc\x1a\x01\x7fd\rYx',p).count(b'Added!')==1
    assert data.read_bytes().endswith(b'abd|07|16\n')
    print('PASS empty, original record, screenshot preview, fade, cancel, EOF, edit, limits')
    for level in (0,19):
        assert b'Add something?' not in launch(b'Yx\rYx',drop(door32(level)))
    config.write_text('Twits=Rex; JoE ;Tom\nminSecurityLevel=5\n')
    assert b'Add something?' not in launch(b'Yx\rYx',drop(door32(99)))
    config.write_text('numberToDisplay=2\nrowStart=9\nmaxPostLength=4\naliasColor=|12\nsysopColor=|14\nblankWallString=no messages\ntwits=\nminSecurityLevel=5\n')
    data.unlink()
    assert b'no messages' in launch(b'N',drop(door32(5)))
    out=launch(b'Ygreen\r\x7f\rYx',p)
    assert b'5 of 4' in out and data.read_bytes().startswith(b'|12')
    assert b'Added!' in launch(b'Ytest\rYx',drop(door32(5,1)))
    assert b'|14            JOE' in data.read_bytes()
    data.write_bytes(b'old\nlast\x1b[2J\nfinal')
    out=launch(b'Yfoo\rYx',p)
    assert b'old' not in out and b'last\x1b' not in out and b'\x1b[9;2H' in out
    assert b'final\n|14' in data.read_bytes()
    config.write_text('rowStart=22\n')
    launch(b'N',p,code=1)
    shutil.copyfile(art/'x-wall.ini',config)
    print('PASS all eight INI settings, malformed settings, last N, incomplete last newline')
    p=drop(door32())
    # Exercise all fourteen slots with a 15-cell alias and 60 visible characters.
    post=b'|03ABCDEFGHIJKLMNO|08: |07'+b'0123456789'*6+b'|07|16'
    data.write_bytes((post+b'\n')*14)
    out=launch(b'N',p)
    for row in range(8,22):
        segment=out.split(('\x1b[%d;2H'%row).encode(),1)[1]
        assert re.sub(rb'\x1b\[[0-9;]*m',b'',segment).startswith(
            b'ABCDEFGHIJKLMNO: '+b'0123456789'*6+b'\x1b[')
    assert b'\x1b[23;25H' in out
    print('PASS ANSI frame, rows 8-21, full-width posts and prompt')
    ansi_frame.unlink()
    frame=root/'x-wall.msg'
    shutil.copyfile(art/'art'/'original.msg',frame)
    out=launch(b'N',p)
    assert b'\x01' not in out and b'Add something?' in out
    (root/'X-WALL.ANS').write_bytes(b'CUSTOM\x1aSAUCE00')
    (root/'header.msg').write_bytes(b'\x01H\x01RFIRST\x01Zbogus')
    (root/'BOX.ANS').write_bytes(b'\x1b[33mBOX\nNEXT\x1aSAUCE')
    out=launch(b'N',p)
    assert b'CUSTOM' in out and b'FIRST' in out and b'BOX\x1b[8;1HNEXT' in out and b'bogus' not in out
    (root/'header.ans').write_bytes(b'SECOND')
    (root/'BOX.ANS').unlink()
    (root/'box.msg').write_bytes(b'\x01GALTBOX')
    out=launch(b'N',p)
    assert b'SECOND' in out and b'FIRST' not in out and b'ALTBOX' in out
    print('PASS stock art, Ctrl-A MSG, ANSI, overrides, SAUCE, header and box')
    data.write_bytes(b'')
    for kind,rows in [('BBSDEV.DRP',drp()),('DOORDROP.INI',ini()),('door32.sys',door32())]:
        charset='utf8' if kind.endswith('INI') else 'cp437'
        out=launch('Ycafé\rYx'.encode(charset),drop(rows,kind))
        assert b'Added!' in out and data.read_bytes().endswith(b'caf\x82|07|16\n')
    before=data.read_bytes()
    assert b'Add something?' not in launch(b'Ytest\rYx',drop(ini(0),'DOORDROP.INI'))
    assert before==data.read_bytes()
    assert b'\x1b' not in launch(b'Yplain\rYx',drop(door32(ansi=0)))
    assert b'plain' in data.read_bytes()
    launch(b'N',drop(['0','0']),code=1)
    print('PASS native drop files, UTF-8 and CP437, plain text, time expired, invalid drop')
    for fn,alias,sec,graph,on in [
        ('DOOR.SYS',9,14,19,'GR'),('SFDOORS.DAT',1,10,9,'TRUE'),('TRIBBS.SYS',1,3,5,'Y'),
        ('CHAIN.TXT',1,10,13,'1'),('CALLINFO.BBS',0,3,5,'COLOR'),('XTRN.DAT',0,12,9,'Yes'),
        ('DORINFO1.DEF',6,10,9,'1'),('DORINFOA.DEF',6,10,9,'1'),('DOORFILE.SR',0,None,1,'1')]:
        rows=['0']*52
        rows[alias]='Joe';rows[graph]=on
        if sec:rows[sec]='20'
        assert (b'Add something?' in launch(b'N',drop(rows,fn)))==bool(sec),fn
    pcb=bytearray(144);pcb[84:109]=b'JOE'.ljust(25);pcb[11]=ord('Y')
    usr=bytearray(258);usr[6]=218;usr[145]=20
    (root/'PCBOARD.SYS').write_bytes(pcb);(root/'USERS.SYS').write_bytes(usr)
    assert b'Add something?' in launch(b'N',str(root/'PCBOARD.SYS'))
    print('PASS legacy drop-file fixtures')
    test_socket()
    assert b'socket test' in data.read_bytes()
    print('PASS inherited TCP socket round trip')
    p=drop(door32())
    data.write_bytes(b'')
    def post(i): return launch(('Ynode%02d\rYx'%i).encode(),p)
    with concurrent.futures.ThreadPoolExecutor(8) as pool: outs=list(pool.map(post,range(16)))
    lines=data.read_bytes().splitlines()
    assert len(set(lines))==len(lines)==16 and all(b'Added!' in out for out in outs)
    out=launch(b'N',p)
    assert out.count(b'node')==14
    print('PASS 16 posts from 8 concurrent processes, last 14 visible')
with tempfile.TemporaryDirectory() as t:
    root=Path(t)
    data=root/'x-wall.dat'
    config=root/'x-wall.ini'
    tests()
