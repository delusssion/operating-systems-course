cd /tmp
echo "hello" > lab1_file.txt
echo "world" >> lab1_file.txt
cat lab1_file.txt | grep world
sleep 1 &
kill $!
wait
rm lab1_file.txt
