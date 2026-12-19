# AIOS mini shell demo script
echo "Hello from AIOS Passport"
echo "---- uname ----"
uname
echo "---- date ----"
date
echo "---- root ----"
ls /
mkdir -p /notes
echo "written by hello.sh" > /notes/hello.txt
echo "---- /notes/hello.txt ----"
cat /notes/hello.txt
