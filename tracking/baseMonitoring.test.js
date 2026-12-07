import test from 'node:test';
import assert from 'node:assert/strict';
import { radarFrame, toGlobal } from './baseTelemetry.js';
import { DEFAULT_TRACKING as config, normalizeTracking } from './trackingConfig.js';
import { fuseFrames, advanceTracks } from './radarTracking.js';
import { updateNfc, trackedPerson, tagUid } from './liveNfc.js';
import { isInsidePerimeter } from './perimeterGeometry.js';

// Selected Full V7 unit cases with synthetic coordinates, timestamps and NFC fixtures.
const now = 1795200000000;
const A='baseA',B='baseB';
const frame = (base,positions,ts=now) => ({base,ts,points:positions.map(([x,y,slot],i)=>({x,y,v:base===A?-10:12,slot:slot??i+1,base,ts}))});
const track = (state,left,right,time) => advanceTracks(state,fuseFrames(left,right,config),time,config);
const empty=()=>({nextId:1,tracks:[]});
const active=s=>s.tracks.filter(t=>t.visible);

test('Signed millimeters project into a shared Cartesian map after base rotation',()=>{
  const a=toGlobal({x:1500,y:2300},config.poses.baseA);
  const b=toGlobal({x:-1500,y:2300},config.poses.baseB);
  assert.deepEqual(a,b);
  const rotated=toGlobal({x:1000,y:2000},{x:3,y:-2,angle:90});
  assert.ok(Math.abs(rotated.x-1)<1e-9 && Math.abs(rotated.y+1)<1e-9);
});
test('Fusion is one-to-one, freshness-aware, and preserves radial speeds per source',()=>{
  const one=fuseFrames(frame(A,[[2.1,3.05]]),frame(B,[[2.18,3.12]]),config);
  assert.equal(one.length,1);assert.deepEqual(one[0].sources,[A,B]);
  assert.deepEqual(one[0].points.map(p=>p.v),[-10,12]);
  assert.equal(fuseFrames(frame(A,[[0,0],[0.4,0]]),frame(B,[[0.02,0],[0.42,0]]),config).length,2);
  assert.equal(fuseFrames(frame(A,[[-3,2],[-2,2],[-1,2]]),frame(B,[[1,2],[2,2],[3,2]]),config).length,6);
  assert.equal(fuseFrames(frame(A,[[0,1]]),frame(B,[[0,1]],now+600),config).length,2);
  assert.equal(fuseFrames(frame(A,[[-0.2,0],[0.2,0]]),frame(B,[[0,0]]),config).length,3);
});
test('Track preserves identity through slot changes, overlap, handoff and brief loss',()=>{
  let s=track(empty(),frame(A,[[0,0,1]]),null,now);
  const id=s.tracks[0].id;
  s.tracks[0].identity={uid:'00AABBCC',profileId:'p'};
  s=track(s,frame(A,[[0.17,0,3]],now+200),frame(B,[[0.19,0]],now+200),now+200);
  assert.equal(active(s)[0].id,id);assert.equal(active(s)[0].identity.uid,'00AABBCC');assert.equal(active(s).length,1);
  s=track(s,null,frame(B,[[0.3,0,2]],now+400),now+400);
  assert.equal(active(s)[0].id,id);
  s=track(s,frame(A,[],now+600),null,now+600);assert.equal(active(s).length,0);
  s=track(s,null,frame(B,[[0.54,0]],now+800),now+800);assert.equal(active(s)[0].id,id);
  s=track(s,null,null,now+800+config.trackAge+1);assert.equal(s.tracks.length,0);
});
test('Predicted trajectories preserve two identities at a crossing and do not swap a tie',()=>{
  let s=track(empty(),frame(A,[[-0.6,0],[0.6,0]]),null,now);
  s.tracks[0].identity={profileId:'p'};s.tracks[1].identity={profileId:'q'};
  s=track(s,frame(A,[[-0.3,0],[0.3,0]],now+200),null,now+200);
  s=track(s,frame(A,[[0,0],[0,0]],now+400),null,now+400);
  assert.equal(active(s).length,0);
  s=track(s,frame(A,[[-0.3,0],[0.3,0]],now+600),null,now+600);
  assert.equal(active(s).find(t=>t.identity.profileId==='p').x,0.3);
  assert.equal(active(s).find(t=>t.identity.profileId==='q').x,-0.3);
});
const profiles=[{id:'p',name:'Synthetic person A',allowed:true},{id:'q',name:'Synthetic person B',allowed:false}];
const tags=[{uid:'00AABBCC',personId:'p'},{uid:'01020304050607',personId:'q'}];
const readers=(uidA,uidB,ts=now)=>Object.fromEntries([[A,uidA],[B,uidB]].map(([base,uid]) =>
  [base,{sensors:{N:{state:'online',record:{present:Boolean(uid),uid},ts}}}]));
test('NFC on each base links nearest logical track, preserves zeros and survives removing the card',()=>{
  assert.equal(tagUid('00:aa:bb:cc'),'00AABBCC');assert.equal(tagUid('01020304050607080910'),'01020304050607080910');
  let s=track(empty(),frame(A,[[-1.5,-0.65]]),frame(B,[[1.5,-0.65]]),now);
  const result=updateNfc(s.tracks,{},readers(tags[0].uid,tags[1].uid),tags,profiles,now,config);
  assert.equal(result.readers.baseA.result,'linked');assert.equal(result.readers.baseB.result,'linked');
  assert.deepEqual(result.tracks.map(t=>t.identity.profileId),['p','q']);
  s=track({...s,tracks:result.tracks},frame(A,[[-1.3,-0.65,3]],now+250),frame(B,[[-1.28,-0.6],[1.5,-0.6]],now+250),now+250);
  const removed=updateNfc(s.tracks,result.readers,readers(null,null,now+250),tags,profiles,now+250,config);
  assert.equal(removed.readers.baseA.uid,null);
  const person=trackedPerson(removed.tracks.find(t=>t.identity?.profileId==='p'),tags,profiles);
  assert.equal(person.base,'Base A + Base B');assert.equal(person.authorized,true);
  assert.equal(trackedPerson(person,[],profiles).identified,false);
});
test('NFC rejects unknown, far, ambiguous, duplicate or stale candidates and times out',()=>{
  const t=(id,x,y,ts=now)=>({id,x,y,ts,visible:true});
  const a=t('a',-1.5,-0.55),b=t('b',-1.4,-0.55);
  const attach=(tracks,r,prior={},at=now)=>updateNfc(tracks,prior,r,tags,profiles,at,config);
  assert.equal(attach([a,b],readers(tags[0].uid,null)).readers.baseA.issue,'ambiguous');
  assert.equal(attach([t('far',3,4)],readers(tags[0].uid,null)).readers.baseA.issue,'expired');
  assert.equal(attach([t('old',-1.5,-0.55,now-601)],readers(tags[0].uid,null)).readers.baseA.issue,'expired');
  assert.equal(attach([a],readers('FFFFFFFF',null)).readers.baseA.issue,'unknown');
  const first=attach([a],readers(tags[0].uid,null));
  const repeat=attach(first.tracks,readers(tags[0].uid,tags[0].uid,now+100),first.readers,now+100);
  assert.equal(repeat.tracks.filter(t=>t.identity).length,1);
  const both=attach([a,t('near-b',1.5,-0.7)],readers(tags[0].uid,tags[0].uid));
  assert.equal(both.tracks.filter(t=>t.identity).length,0);
  const pending=attach([],readers(tags[0].uid,null));
  const expired=attach([a],readers(tags[0].uid,null,now+config.nfcWait+1),pending.readers,now+config.nfcWait+1);
  assert.equal(expired.readers.baseA.result,'expired');assert.equal(expired.tracks[0].identity,undefined);
});
test('Association defaults use 15 s NFC wait and 5 s track retention and accept 30 s',()=>{
  assert.deepEqual([config.fusionDistance,config.fusionTime,config.nfcDistance,config.nfcWait,config.trackAge],
    [1,500,1.5,15000,5000]);
  const max=normalizeTracking({nfcWait:30000,trackAge:30000});
  assert.deepEqual([max.nfcWait,max.trackAge],[30000,30000]);
  const over=normalizeTracking({nfcWait:30001,trackAge:30001});
  assert.deepEqual([over.nfcWait,over.trackAge],[15000,5000]);
});

test('A retained identity can rejoin within 30 s but the recovery radius stays bounded',()=>{
  const long={...config,trackAge:30000};
  let initial=advanceTracks(empty(),[{x:0,y:0,ts:now}],now,long);
  initial.tracks[0].identity={profileId:'p'};
  const hidden=advanceTracks(initial,[],now+300,long);
  const reacquired=advanceTracks(hidden,[{x:.2,y:0,ts:now+29999}],now+29999,long);
  assert.equal(active(reacquired)[0].identity.profileId,'p');
  const distant=advanceTracks(hidden,[{x:4,y:0,ts:now+29999}],now+29999,long);
  assert.equal(active(distant)[0].identity,null);
  const expired=advanceTracks(hidden,[{x:.2,y:0,ts:now+30001}],now+30001,long);
  assert.equal(active(expired)[0].identity,null);
});

test('Perimeter cross products accept an edge and reject points outside',()=>{
  assert.equal(isInsidePerimeter({x:0,y:0.5}),true);
  assert.equal(isInsidePerimeter({x:0,y:0}),true);
  assert.equal(isInsidePerimeter({x:0,y:-0.1}),false);
});

test('Frame conversion distinguishes an empty valid frame from an unavailable sensor',()=>{
  const status = (state,count)=>({sensors:{rad:{state,ts:now,record:{count,s1:{x:1500,y:2000,v:7}}}}});
  assert.equal(radarFrame(A,status('stale',1),config.poses.baseA),null);
  assert.equal(radarFrame(A,status('online',0),config.poses.baseA).points.length,0);
  assert.deepEqual(radarFrame(A,status('online',1),config.poses.baseA).points[0],
    {x:0,y:1,v:7,ts:now,base:A,slot:'s1'});
});
