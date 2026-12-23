const R="/Applications/Max.app/Contents/Resources/C74/packages/RNBO/server/node_modules/@rnbo/";
const xr=require(R+"xam-runner"), g=require(R+"grpc"), {buildController}=(()=>{return require(R+"../../dist/controllers/build.js")})();
const fs=require("fs"); const [,,inp,out]=process.argv;
const obj=JSON.parse(fs.readFileSync(inp));
const lang=(g.rnbo_proto||require(R+"grpc/proto").rnbo_proto).CodegenLanguage.CODEGEN_LANGUAGE_CPP;
const ctx={reportCodegenProgress:(p,m)=>console.log(p|0,m)};
xr.codegenInvocationStorage.run(ctx,()=>{
  const inv=xr.createInvocation((x=>x.default||x)(require(R+"xam")),obj.patcher||obj,{language:lang});
  return inv.call();
}).then(r=>{fs.writeFileSync(out,r.code);fs.writeFileSync(out+".json",JSON.stringify(r.desc,null,1));console.log(r.status,JSON.stringify(r.messages).slice(0,1500));process.exit(0)}).catch(e=>{console.log("ERR",e.message,JSON.stringify(e.messages||"").slice(0,2000),e.stack);process.exit(1)});
