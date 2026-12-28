const assert=require('node:assert/strict')
const scripts=[...require('fs').readFileSync(__dirname+'/XXPRO.html','utf8').matchAll(/<script>([\s\S]*?)<\/script>/g)]
new Function(scripts[1][1])
const {decode,packet,relay,allow}=new Function(scripts[0][1]+';return {decode,packet,relay,allow}')()
const parse=h=>decode(Buffer.from(h,'hex'))
assert.deepEqual(parse('4400b80ba400b400'),{s:30,c:82,p:180})
assert.deepEqual(parse('5100010203ffff'),{m:197121,p:-1})
assert.throws(()=>parse('44000000'))
assert(allow('MyWhoosh',180))
assert(!allow('智骑',180))
assert(!allow('MyWhoosh',501))
let a=0,z=0
for(let i=0;i<36000;i++)relay(packet(i%500,82.5,31.25),d=>{a++;d.p=-1},d=>{assert.deepEqual(d,{p:i%500,c:82.5,s:31.25});z++})
assert.equal(a,36000);assert.equal(z,a);console.log('PASS',a,z)
