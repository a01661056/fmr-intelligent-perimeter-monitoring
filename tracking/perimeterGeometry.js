import {devices,isNode} from './data.js';

export const perimeterNodes=devices.filter(isNode);
const [apex,left,right]=perimeterNodes;
const sideMeters=right.x-left.x;
export const PERIMETER_GEOMETRY={
  sideMeters,
  areaSquareMeters:sideMeters*(apex.y-left.y)/2,
  nodes:Object.fromEntries(perimeterNodes.map(({short,x,y})=>['nodo'+short,{x,y}])),
};

export function isInsidePerimeter(person){
 const vertices=perimeterNodes;
 const crosses=vertices.map((a,i)=>{
  const b=vertices[(i+1)%vertices.length];
  return (b.x-a.x)*(person.y-a.y)-(b.y-a.y)*(person.x-a.x);
 });
 return crosses.every(v=>v>=-1e-9)||crosses.every(v=>v<=1e-9);
}
