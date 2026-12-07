// Source excerpt: UID validation only. Error messages translated.
export function normalizeUid(input){
 if(typeof input!=='string'||!/^[\da-fA-F:\s-]+$/.test(input))throw Error('Invalid UID. Use hexadecimal with optional separators.');
 const key=input.replace(/[:\s-]/g,'').toUpperCase();
 if(![8,14,20].includes(key.length))throw Error('The UID must contain 4, 7, or 10 bytes.');
 return key;
}
