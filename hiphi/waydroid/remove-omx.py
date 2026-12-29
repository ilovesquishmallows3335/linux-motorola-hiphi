import re, os
base='/var/lib/waydroid/'
name='vendor/etc/vintf/manifest.xml'
s=open(base+'rootfs/'+name).read()
n,k=re.subn(r'[ \t]*<hal\b(?:(?!</hal>).)*?<name>android\.hardware\.media\.omx</name>.*?</hal>\n?','',s,flags=re.S)
if k==1:
    os.makedirs(os.path.dirname(base+'overlay/'+name),exist_ok=True)
    open(base+'overlay/'+name,'w').write(n)
print('fixed' if k==1 else 'nothing changed: %d matches' % k)
