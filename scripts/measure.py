from playwright.sync_api import sync_playwright
with sync_playwright() as pw:
 b=pw.chromium.launch(channel='chrome',args=['--no-sandbox'])
 p=b.new_page(ignore_https_errors=True)
 p.on('requestfailed',lambda r:print(r.failure,r.url) if r.resource_type=='stylesheet' else None)
 p.on('console',lambda c:print(c.text[:200]) if 'style' in c.text else None)
 p.on('response',lambda r: print(r.status,r.url) if r.status>=400 else None)
 for path in ['' , 'tree/gh','blob/gh/README.md']:
  p.goto('https://github.com/lee-seungjae/Muffin.gh/'+path,timeout=60000)
  p.wait_for_selector('article.markdown-body'); p.wait_for_timeout(1500)
  print(p.title(),p.evaluate('document.styleSheets.length'))
  for w in [1280,1366,1440,1536,1920,2560]:
   p.set_viewport_size(dict(width=w,height=1000))
   print(w,p.evaluate('''()=>[...document.querySelectorAll('article.markdown-body')].map(a=>{let t=a.querySelector(':scope > p')||a.appendChild(document.createElement('p'));t.innerText='가'.repeat(120);let r=new Range(),n=1;r.setStart(t.firstChild,0);while(n<=120){r.setEnd(t.firstChild,n);if(r.getClientRects().length>1)break;n++}return [a.offsetWidth,t.offsetWidth,t.getBoundingClientRect().left,getComputedStyle(t).fontSize,n-1]})'''))
  print("First line",p.evaluate("""()=>{let t=document.querySelector('article.markdown-body > p');t.textContent='문서를 작성할 때 화면에 보이는 줄바꿈이 깃허브에서도 같은 위치에 나타나는지 확인하기 위해 한글 문장을 길게 입력합니다. '.repeat(3);let r=new Range();r.setStart(t.firstChild,0);for(let n=1;n<=t.textContent.length;n++){r.setEnd(t.firstChild,n);if(r.getClientRects().length>1)return t.textContent.slice(0,n-1)}}"""))
  import base64,re
  p.set_viewport_size(dict(width=1440,height=900))
  t=p.locator("article.markdown-body > p").first
  t.scroll_into_view_if_needed()
  print("paragraph",t.bounding_box())
  data=base64.b64encode(t.screenshot(path=('repo' if not path else 'branch' if path.startswith('tree') else 'file')+'.png')).decode()
  for chunk in re.findall(".{1,3000}",data):
   print("preview-"+("repo" if not path else "branch" if path.startswith("tree") else "file")+" "+chunk)
