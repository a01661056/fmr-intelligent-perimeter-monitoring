// Source excerpt: geometry only. Display labels translated.
export const devices=[
 {id:'n1',short:'1',name:'Node 1',type:'Perimeter vertex',x:0,y:Math.sqrt(3)},
 {id:'n2',short:'2',name:'Node 2',type:'Perimeter vertex',x:-1,y:0},
 {id:'n3',short:'3',name:'Node 3',type:'Perimeter vertex',x:1,y:0},
 {id:'a',short:'A',name:'Base A',type:'Sensing station',x:-1.5,y:-1},
 {id:'b',short:'B',name:'Base B',type:'Sensing station',x:1.5,y:-1},
];
export const isNode=d=>d.id.startsWith('n');
