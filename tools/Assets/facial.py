"""Preserve the authored PS2 face inside the engine's 32-node CPed skeleton.

All matrices below act on column vectors. Source RW skin matrices are stored
as rows. For a face joint j the pre-skin motion is
    bind(head) * animated(head -> j) * inverse_bind(j).
The host then applies the current head and body transform exactly once.
"""
import struct
import numpy as np

HEAD=5
NAMES=('csplr','csjerry')
RATE=60
SCALE=262144
FRAMES=8413

def need(ok,why):
    if not ok: raise ValueError(why)

def collect(check,view,converter,models,names=NAMES):
    """Reuse the validated native clump before reduction to 32 SA slots."""
    source={}
    original=check.check_mesh_binding
    def inspect(name,clump,mapping):
        count=original(name,clump,mapping)
        if name in names: source[name]=clump
        return count
    check.check_mesh_binding=inspect
    try:
        results=check.original_models(view,converter,models)
    finally:
        check.check_mesh_binding=original
    need(set(source)==set(names),'incomplete face cast')
    return source,results

def interpolate(keys,bind,count):
    k=keys.astype(float)
    time=np.cumsum(k[:,4])*RATE
    need(time[0]==0 and np.all(np.diff(time)>=0),'invalid face timestamps')
    t=np.arange(count)
    a=np.maximum(np.searchsorted(time,t,side='right')-1,0)
    b=np.minimum(a+1,len(k)-1)
    q=k[:,:4]
    q/=np.linalg.norm(q,axis=1)[:,None]
    span=time[b]-time[a]
    u=np.divide(t-time[a],span,out=np.zeros_like(span),where=span>0)[:,None]
    dot=(q[a]*q[b]).sum(axis=1)[:,None]
    angle=np.arccos(np.minimum(np.abs(dot),1))
    rot=(1-u)*np.sinc((1-u)*angle/np.pi)*q[a]+u*np.sinc(u*angle/np.pi)*np.where(dot<0,-q[b],q[b])
    x,y,z,w=(rot/np.linalg.norm(rot,axis=1)[:,None]).T
    m=np.tile(bind,(count,1,1))
    m[:,:3,:3]=np.column_stack((
        1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w),
        2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w),
        2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)
    )).reshape(-1,3,3)
    if k.shape[1]==8:
        m[:,:3,3]=(1-u)*k[a,5:]+u*k[b,5:]
    return m

def merged_skin(ck,mesh,selected,raw):
    # Only relocate weights already on SA facial joints. Retain neck, chest
    # and clavicle influences even for vertices on the jaw/neck boundary.
    result=bytearray(mesh)
    clump=ck.part(memoryview(result),16)
    dst=ck.geometries(clump)[0]
    need(ck.part(dst,1)==raw,'mismatched vertex order')
    pal=ck.palettes(clump)
    ids,w,inv=ck.skin_arrays(dst)
    ids=ids.reshape(-1,4)
    w=w.reshape(-1,4)
    dense=np.zeros((len(selected),len(pal)),dtype=np.float32)
    lut=np.arange(len(pal))
    lut[[pal[6],pal[7],pal[8]]]=pal[HEAD]
    np.add.at(dense,(np.arange(len(selected))[:,None],lut[ids[selected]]),w[selected])
    order=np.argsort(-dense,axis=1,kind='stable')[:,:4]
    values=np.take_along_axis(dense,order,axis=1)
    ids[selected]=np.where(values>0,order,0)
    w[selected]=values
    need(np.allclose(w.sum(axis=1),1,atol=1e-5),'bad collapsed skin weights')
    return result

def audit(tree,tracks,pal,inverse,source_slots,source_weights,base,packed,face,frames):
    """Cross-check actual encoded vertex positions with full source skinning.
    Use the original joint hierarchy, including mixed neck/shoulder vertices.
    No retargeted SA animation or camera transforms enter this check.
    """
    ticks=np.array([0,1,347,661,1291,1818,2340,2417,2812,3261,4148,5226,5694,6367,7800,8412])
    ticks=np.unique(np.r_[ticks[ticks<frames],frames-1])
    world=[]
    matrices=np.zeros((len(ticks),len(pal),4,4))
    for tag,parent,rest in tree:
        local=interpolate(tracks[tag],rest,frames)[ticks] if tag in tracks else rest[None]
        m=world[parent]@local if parent>=0 else np.broadcast_to(local,(len(ticks),4,4))
        world.append(m)
        if tag in pal:matrices[:,pal[tag]]=m@inverse[pal[tag]]
    collapsed=source_slots.copy()
    collapsed[np.isin(source_slots,[pal[t] for t in face])]=pal[HEAD]
    def apply(slots,points):
        linear=(matrices[:,slots]*source_weights[None,:,:,None,None]).sum(axis=2)
        return np.einsum('tnij,tnj->tni',linear[:,:,:3,:3],points)+linear[:,:,:3,3]
    expected=apply(source_slots,np.broadcast_to(base,(len(ticks),*base.shape)))
    actual=apply(collapsed,base+packed[ticks,:,:3]/SCALE)
    err=float(np.linalg.norm(actual-expected,axis=2).max())
    need(err<.000005,'face reference mismatch '+str(err))
    return dict(ticks=len(ticks),samples=int(len(base)*len(ticks)),max_error_mm=round(err*1000,6))

def bake(ck,source,tracks,mesh,folder,name,frames=FRAMES):
    geometry,=ck.geometries(source)
    raw=ck.part(geometry,1)
    flags,triangles,vertices,morphs=struct.unpack_from('<4I',raw)
    need(flags in (0x10037,0x10077) and morphs==1 and vertices<65536,'unexpected native geometry')
    offset=16+8*(vertices+triangles)+24
    need(len(raw)==offset+24*vertices,'bad morph target')
    data=np.frombuffer(raw,'<f4',vertices*6,offset).reshape(2,vertices,3)
    pal=ck.palettes(source)
    slots,weights,ib=ck.skin_arrays(geometry)
    ib=ib.astype(float).reshape(-1,4,4).transpose(0,2,1)
    ib[:,3,:]=[0,0,0,1]
    head_bind=np.linalg.inv(ib[pal[HEAD]])
    weights=weights.reshape(-1,4).astype(float)
    slots=slots.reshape(-1,4)
    tree=ck.frame_tree(source)
    parents={tag:tree[p][0] for tag,p,_ in tree if tag is not None and p>=0}
    bind={tag:m for tag,_,m in tree}
    # Some PS2 face channels start with a displaced key (+10 on every
    # translation axis). Restore only that flagged local key, keeping the
    # authored sequence, root transform, rotations and time deltas intact.
    tracks=tracks.copy()
    rel={HEAD:np.eye(4)}
    for tag,_,_ in tree:
        parent=parents.get(tag)
        if parent in rel:
            need(tag in tracks and tag in pal,'incomplete PS2 face rig')
            k=tracks[tag]
            if k.shape[1]==8 and len(k)>1 and np.all(np.abs(k[0,5:].astype(float)-10)<.25) and np.all(np.abs(k[1,5:])<.25):
                tracks[tag]=k.astype(float)
                tracks[tag][0,5:]-=10
            rel[tag]=rel[parent]@interpolate(tracks[tag],bind[tag],frames)
    face=set(rel)-{HEAD}
    need(0<len(face)<=32 and {38,39,47,48}.intersection(face),'face joints missing '+str(sorted(face)))
    facial=np.isin(slots,[pal[t] for t in face])
    selected=np.flatnonzero(np.any(facial&(weights>0),axis=1))
    need(0<len(selected)<=min(vertices,4096),'unexpected face vertex count')
    # Delta is relative to head-only binding. Absolute source positions are
    # retained separately in the DFF. Normal vectors use the linear part.
    base=data[:,selected].astype(float)
    delta=np.zeros((frames,len(selected),2,3),dtype=np.float32)
    for tag in sorted(face):
        v,i=np.where((slots[selected]==pal[tag])&(weights[selected]>0))
        transform=head_bind@rel[tag]@ib[pal[tag]]-np.eye(4)
        for j in range(2):
            change=transform[:,:3,:3]@base[j,v].T
            if j==0:change+=transform[:,:3,3,None]
            delta[:,v,j,:]+=change.transpose(0,2,1)*weights[selected[v],i][None,:,None]
    # A few vertices also belong to the neck / upper torso. Invert the
    # collapsed blended rotation there, so the body weights stay continuous.
    nonface=~(facial|(slots==pal[HEAD]))&(weights>0)
    mixed=np.flatnonzero(nonface[selected].any(axis=1))
    world={}
    def rotation(t):
        if t is None:return np.eye(3)
        if t not in world:
            m=interpolate(tracks[t],bind[t],frames) if t in tracks else bind[t][None]
            world[t]=rotation(parents.get(t))@m[:,:3,:3]
        return world[t]
    invhead=np.linalg.inv(rotation(HEAD)@ib[pal[HEAD],:3,:3])
    blend=np.tile(np.eye(3),(frames,len(mixed),1,1))
    for t,j in pal.items():
        if t in rel:continue
        v,i=np.where((slots[selected[mixed]]==j)&(weights[selected[mixed]]>0))
        if not len(v):continue
        matrix=invhead@rotation(t)@ib[j,:3,:3]-np.eye(3)
        blend[:,v]+=matrix[:,None]*weights[selected[mixed[v]],i][None,:,None,None]
    delta[:,mixed]=np.linalg.solve(blend,delta[:,mixed].transpose(0,1,3,2)).transpose(0,1,3,2)
    pos=np.rint(delta[:,:,0]*SCALE)
    need(np.isfinite(pos).all() and np.abs(pos).max()<32768,'implausible facial displacement '+str(np.abs(pos).max()/SCALE)+' frame '+str(np.unravel_index(np.abs(pos).argmax(),pos.shape)))
    n=base[1]+delta[:,:,1]
    n/=np.maximum(np.linalg.norm(n,axis=2,keepdims=True),1e-8)
    packed=np.concatenate((pos,np.rint(n*32767)),axis=2).astype('<i2')
    validation=audit(tree,tracks,pal,ib,slots[selected],weights[selected],base[0],packed,face,frames)
    folder.mkdir(exist_ok=True)
    (folder/(name+'.dff')).write_bytes(merged_skin(ck,mesh,selected,raw))
    with (folder/(name+'.bin')).open('wb') as f:
        f.write(struct.pack('<4s5I',b'FAC1',vertices,len(selected),frames,RATE,SCALE))
        f.write(selected.astype('<u2').tobytes())
        f.write(base[0].astype('<f4').tobytes())
        f.write(packed.tobytes())
    return dict(validation=validation,joints=len(face),vertices=len(selected),mixed=len(mixed),frames=frames,
                peak_mm=round(float(np.linalg.norm(delta[:,:,0],axis=2).max())*1000,3))
