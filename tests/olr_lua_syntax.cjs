// Generate a private syntax probe for LuaJIT. Pipe stdout into a temporary
// file. It embeds the user's VFS dump. Do not include it in release packages.
const fs = require('node:fs');
const path = require('node:path');
const dir = process.argv[2];
console.log('local count,errors=0,0\nlocal function check(file,src)\n' +
    'count=count+1\nlocal fn,err=loadstring(src,"@"..file)\n' +
    'if not fn then print(err) errors=errors+1 end end');
for (const file of fs.readdirSync(dir).sort()) {
    if (!file.endsWith('.script') || file.startsWith('-')) continue;
    const src = fs.readFileSync(path.join(dir, file), 'utf8');
    let sep = '===';
    while (src.includes(']' + sep + ']')) sep += '=';
    console.log('check(' + JSON.stringify(file) + ',[' + sep + '[\n' + src + ']' + sep + '])');
}
console.log('print("checked",count,"errors",errors)');

